/* json.c —— 递归下降 JSON 解析器实现
 * 设计取向：只读、零依赖、容错。解析失败时整个文档作废（不做部分恢复），
 * 因为数据都来自我们自己的 JS 引擎，格式是可信的。
 *
 * 性能相关：
 *   - 数组/对象按容量倍增扩容，避免逐项 realloc；
 *   - 无转义的字符串一次扫描直接 memcpy；
 *   - json_parse_ref() 不复制字符串，只在节点里记下原文切片，
 *     需要时再用 json_unescape() 解码（供大配置「懒解析」使用）。
 */
#include "json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 嵌套深度上限：防止畸形输入把栈打爆 */
#define JSON_MAX_DEPTH 64

struct Json {
    JsonType type;
    union {
        struct { double num; int is_int; } n;
        struct { int b; } bo;
        struct {
            char *s;            /* 解码后的字符串（json_parse 拥有；ref 模式为 NULL） */
            size_t len;
            const char *raw;    /* ref 模式：指向源文本中的原始片段（不含引号） */
            size_t rawlen;
        } str;
        struct {
            struct Json **items;
            char **keys;       /* 仅对象使用 */
            int count;
            int cap;
        } coll;
    } u;
};

typedef struct {
    const char *p;
    const char *start;
    char *err;
    size_t errlen;
    int failed;
    int ref;            /* 1 = 字符串只记切片，不复制/解码 */
} Parser;

/* ---------- 错误 ---------- */

static void set_err(Parser *ps, const char *msg) {
    if (ps->failed) return;          /* 只报第一个错误 */
    ps->failed = 1;
    if (ps->err && ps->errlen) {
        snprintf(ps->err, ps->errlen, "%s（第 %ld 字节）", msg, (long)(ps->p - ps->start));
    }
}

/* ---------- 基础 ---------- */

static void skip_ws(Parser *ps) {
    while (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r') ps->p++;
}

static Json *new_node(JsonType t) {
    Json *j = (Json *)calloc(1, sizeof(Json));
    if (j) j->type = t;
    return j;
}

void json_free(Json *j) {
    if (!j) return;
    switch (j->type) {
    case JSON_STR:
        free(j->u.str.s);
        break;
    case JSON_ARR:
    case JSON_OBJ:
        for (int i = 0; i < j->u.coll.count; i++) {
            json_free(j->u.coll.items[i]);
            if (j->u.coll.keys) free(j->u.coll.keys[i]);
        }
        free(j->u.coll.items);
        free(j->u.coll.keys);
        break;
    default:
        break;
    }
    free(j);
}

/* ---------- 字符串 ---------- */

static int hex4(const char *p, unsigned *out) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    *out = v;
    return 1;
}

/* 把 UTF-16 码点写到 UTF-8 缓冲（仅用于 \uXXXX 解码结果）。
 * 输出长度严格不超过 4 字节/码点。 */
static size_t put_utf8(char *out, unsigned cp) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* 扫描一个字符串（ps->p 指向开引号），校验转义，返回原文切片。
 * 调用后 ps->p 指向闭引号之后。 */
static int scan_string(Parser *ps, const char **raw, size_t *rawlen) {
    if (*ps->p != '"') { set_err(ps, "字符串缺少开引号"); return 0; }
    ps->p++;
    const char *s = ps->p;
    while (*ps->p && *ps->p != '"') {
        unsigned char c = (unsigned char)*ps->p;
        if (c == '\\') {
            ps->p++;
            switch (*ps->p) {
            case '"': case '\\': case '/': case 'b':
            case 'f': case 'n': case 'r': case 't':
                ps->p++;
                break;
            case 'u': {
                unsigned cp = 0;
                if (!hex4(ps->p + 1, &cp)) { set_err(ps, "\\u 转义格式错误"); return 0; }
                ps->p += 5;
                /* 代理对：高位 D800-DBFF 后紧跟低位 DC00-DFFF 时一起消费 */
                if (cp >= 0xD800 && cp <= 0xDBFF &&
                    ps->p[0] == '\\' && ps->p[1] == 'u') {
                    unsigned lo = 0;
                    if (hex4(ps->p + 2, &lo) && lo >= 0xDC00 && lo <= 0xDFFF)
                        ps->p += 6;
                }
                break;
            }
            default:
                set_err(ps, "未知的转义字符");
                return 0;
            }
        } else {
            ps->p++;
        }
    }
    if (*ps->p != '"') { set_err(ps, "字符串未闭合"); return 0; }
    *raw = s;
    *rawlen = (size_t)(ps->p - s);
    ps->p++;
    return 1;
}

/* 解码一段 JSON 字符串内容（不含引号，可含转义）为普通字符串。
 * 解码后长度一定不超过 rawlen，返回 malloc 串（调用方 free）。 */
static char *decode_string(const char *raw, size_t rawlen) {
    char *out = (char *)malloc(rawlen + 1);
    if (!out) return NULL;
    size_t k = 0;
    const char *p = raw, *end = raw + rawlen;
    while (p < end) {
        unsigned char c = (unsigned char)*p;
        if (c != '\\' || p + 1 >= end) {
            out[k++] = (char)c;
            p++;
            continue;
        }
        p++;
        switch (*p) {
        case '"':  out[k++] = '"';  p++; break;
        case '\\': out[k++] = '\\'; p++; break;
        case '/':  out[k++] = '/';  p++; break;
        case 'b':  out[k++] = '\b'; p++; break;
        case 'f':  out[k++] = '\f'; p++; break;
        case 'n':  out[k++] = '\n'; p++; break;
        case 'r':  out[k++] = '\r'; p++; break;
        case 't':  out[k++] = '\t'; p++; break;
        case 'u': {
            unsigned cp = 0;
            if (p + 5 > end || !hex4(p + 1, &cp)) {
                out[k++] = 'u';
                p++;
                break;
            }
            p += 5;
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                if (p + 6 <= end && p[0] == '\\' && p[1] == 'u') {
                    unsigned lo = 0;
                    if (hex4(p + 2, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        p += 6;
                    } else {
                        cp = 0xFFFD;
                    }
                } else {
                    cp = 0xFFFD;
                }
            } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                cp = 0xFFFD;
            }
            k += put_utf8(out + k, cp);
            break;
        }
        default:
            out[k++] = *p++;
            break;
        }
    }
    out[k] = 0;
    return out;
}

/* 解析字符串节点。ref 模式下只记切片；否则无转义时一次 memcpy，
 * 有转义时走解码。 */
static Json *parse_string(Parser *ps) {
    const char *raw = NULL;
    size_t rawlen = 0;
    if (!scan_string(ps, &raw, &rawlen)) return NULL;
    Json *j = new_node(JSON_STR);
    if (!j) return NULL;
    if (ps->ref) {
        j->u.str.raw = raw;
        j->u.str.rawlen = rawlen;
        return j;
    }
    if (!memchr(raw, '\\', rawlen)) {
        char *s = (char *)malloc(rawlen + 1);
        if (!s) { free(j); return NULL; }
        memcpy(s, raw, rawlen);
        s[rawlen] = 0;
        j->u.str.s = s;
        j->u.str.len = rawlen;
    } else {
        char *s = decode_string(raw, rawlen);
        if (!s) { free(j); return NULL; }
        j->u.str.s = s;
        j->u.str.len = strlen(s);
    }
    return j;
}

/* 解析对象键名（总是返回独立字符串，键必须自持） */
static char *parse_key(Parser *ps) {
    const char *raw = NULL;
    size_t rawlen = 0;
    if (!scan_string(ps, &raw, &rawlen)) return NULL;
    if (!memchr(raw, '\\', rawlen)) {
        char *s = (char *)malloc(rawlen + 1);
        if (!s) return NULL;
        memcpy(s, raw, rawlen);
        s[rawlen] = 0;
        return s;
    }
    return decode_string(raw, rawlen);
}

/* ---------- 数字 ---------- */

static Json *parse_number(Parser *ps) {
    const char *s = ps->p;
    if (*ps->p == '-' || *ps->p == '+') ps->p++;
    int digits = 0, is_int = 1;
    while (*ps->p >= '0' && *ps->p <= '9') { ps->p++; digits++; }
    if (*ps->p == '.') {
        is_int = 0;
        ps->p++;
        while (*ps->p >= '0' && *ps->p <= '9') { ps->p++; digits++; }
    }
    if (*ps->p == 'e' || *ps->p == 'E') {
        is_int = 0;
        ps->p++;
        if (*ps->p == '-' || *ps->p == '+') ps->p++;
        while (*ps->p >= '0' && *ps->p <= '9') ps->p++;
    }
    if (!digits) { set_err(ps, "数字格式错误"); return NULL; }

    char tmp[64];
    size_t n = (size_t)(ps->p - s);
    if (n >= sizeof(tmp)) { set_err(ps, "数字过长"); return NULL; }
    memcpy(tmp, s, n);
    tmp[n] = 0;

    Json *j = new_node(JSON_NUM);
    if (!j) return NULL;
    j->u.n.num = strtod(tmp, NULL);
    j->u.n.is_int = is_int;
    return j;
}

/* ---------- 复合结构 ---------- */

static Json *parse_value(Parser *ps, int depth);

static Json *parse_array(Parser *ps, int depth) {
    ps->p++;   /* [ */
    Json *arr = new_node(JSON_ARR);
    if (!arr) { set_err(ps, "内存不足"); return NULL; }
    int cap = 0;

    skip_ws(ps);
    if (*ps->p == ']') { ps->p++; return arr; }

    for (;;) {
        Json *item = parse_value(ps, depth + 1);
        if (!item) { json_free(arr); return NULL; }

        if (arr->u.coll.count == cap) {
            int nc = cap ? cap * 2 : 8;
            Json **ni = (Json **)realloc(arr->u.coll.items,
                                         sizeof(Json *) * (size_t)nc);
            if (!ni) { json_free(item); json_free(arr); set_err(ps, "内存不足"); return NULL; }
            arr->u.coll.items = ni;
            cap = nc;
        }
        arr->u.coll.items[arr->u.coll.count++] = item;

        skip_ws(ps);
        if (*ps->p == ',') { ps->p++; skip_ws(ps); continue; }
        if (*ps->p == ']') { ps->p++; return arr; }
        set_err(ps, "数组缺少逗号或右方括号");
        json_free(arr);
        return NULL;
    }
}

static Json *parse_object(Parser *ps, int depth) {
    ps->p++;   /* { */
    Json *obj = new_node(JSON_OBJ);
    if (!obj) { set_err(ps, "内存不足"); return NULL; }
    int cap = 0;

    skip_ws(ps);
    if (*ps->p == '}') { ps->p++; return obj; }

    for (;;) {
        skip_ws(ps);
        char *key = parse_key(ps);
        if (!key) { json_free(obj); return NULL; }

        skip_ws(ps);
        if (*ps->p != ':') { set_err(ps, "缺少冒号"); free(key); json_free(obj); return NULL; }
        ps->p++;

        Json *val = parse_value(ps, depth + 1);
        if (!val) { free(key); json_free(obj); return NULL; }

        if (obj->u.coll.count == cap) {
            int nc = cap ? cap * 2 : 8;
            Json **ni = (Json **)realloc(obj->u.coll.items,
                                          sizeof(Json *) * (size_t)nc);
            if (!ni) { free(key); json_free(val); json_free(obj); set_err(ps, "内存不足"); return NULL; }
            obj->u.coll.items = ni;
            char **nk = (char **)realloc(obj->u.coll.keys,
                                         sizeof(char *) * (size_t)nc);
            if (!nk) { obj->u.coll.cap = nc; free(key); json_free(val); json_free(obj); set_err(ps, "内存不足"); return NULL; }
            obj->u.coll.keys = nk;
            cap = nc;
        }
        obj->u.coll.keys[obj->u.coll.count] = key;
        obj->u.coll.items[obj->u.coll.count] = val;
        obj->u.coll.count++;

        skip_ws(ps);
        if (*ps->p == ',') { ps->p++; continue; }
        if (*ps->p == '}') { ps->p++; return obj; }
        set_err(ps, "对象缺少逗号或右花括号");
        json_free(obj);
        return NULL;
    }
}

static Json *parse_literal(Parser *ps, const char *lit, JsonType t, int bval) {
    size_t n = strlen(lit);
    if (strncmp(ps->p, lit, n) != 0) { set_err(ps, "无法识别的字面量"); return NULL; }
    ps->p += n;
    Json *j = new_node(t);
    if (!j) return NULL;
    if (t == JSON_BOOL) j->u.bo.b = bval;
    return j;
}

static Json *parse_value(Parser *ps, int depth) {
    if (depth > JSON_MAX_DEPTH) { set_err(ps, "嵌套层级过深"); return NULL; }
    skip_ws(ps);
    switch (*ps->p) {
    case '{': return parse_object(ps, depth);
    case '[': return parse_array(ps, depth);
    case '"': return parse_string(ps);
    case 't': return parse_literal(ps, "true", JSON_BOOL, 1);
    case 'f': return parse_literal(ps, "false", JSON_BOOL, 0);
    case 'n': return parse_literal(ps, "null", JSON_NULL, 0);
    case 0:   set_err(ps, "文档意外结束"); return NULL;
    default:  return parse_number(ps);
    }
}

/* ---------- 对外接口 ---------- */

static Json *parse_impl(const char *text, char *err, size_t errlen, int ref) {
    if (!text) {
        if (err && errlen) snprintf(err, errlen, "输入为空");
        return NULL;
    }
    Parser ps = { text, text, err, errlen, 0, ref };
    if (err && errlen) err[0] = 0;

    Json *root = parse_value(&ps, 0);
    if (!root) return NULL;

    skip_ws(&ps);
    if (*ps.p) {          /* 尾巴还有垃圾 */
        set_err(&ps, "文档结束后仍有内容");
        json_free(root);
        return NULL;
    }
    return root;
}

Json *json_parse(const char *text, char *err, size_t errlen) {
    return parse_impl(text, err, errlen, 0);
}

Json *json_parse_ref(const char *text, char *err, size_t errlen) {
    return parse_impl(text, err, errlen, 1);
}

JsonType json_type(const Json *j) { return j ? j->type : JSON_NULL; }

const Json *json_at(const Json *j, int index) {
    if (!j || j->type != JSON_ARR) return NULL;
    if (index < 0 || index >= j->u.coll.count) return NULL;
    return j->u.coll.items[index];
}

const char *json_key_at(const Json *j, int index) {
    if (!j || j->type != JSON_OBJ) return NULL;
    if (index < 0 || index >= j->u.coll.count) return NULL;
    return j->u.coll.keys[index];
}

const Json *json_value_at(const Json *j, int index) {
    if (!j || j->type != JSON_OBJ) return NULL;
    if (index < 0 || index >= j->u.coll.count) return NULL;
    return j->u.coll.items[index];
}

int json_len(const Json *j) {
    if (!j) return 0;
    if (j->type == JSON_ARR || j->type == JSON_OBJ) return j->u.coll.count;
    if (j->type == JSON_STR) return (int)(j->u.str.raw ? j->u.str.rawlen : j->u.str.len);
    return 0;
}

/* 按单个 key/下标取子节点 */
static const Json *step(const Json *j, const char *key) {
    if (!j) return NULL;
    if (j->type == JSON_OBJ) {
        for (int i = 0; i < j->u.coll.count; i++)
            if (strcmp(j->u.coll.keys[i], key) == 0) return j->u.coll.items[i];
        return NULL;
    }
    if (j->type == JSON_ARR) {
        char *end = NULL;
        long idx = strtol(key, &end, 10);
        if (end == key || *end) return NULL;
        if (idx < 0 || idx >= j->u.coll.count) return NULL;
        return j->u.coll.items[idx];
    }
    return NULL;
}

const Json *json_get(const Json *j, const char *key) {
    /* 允许把路径直接传给 json_get（"a.b.0.c"），行为与 json_path 一致 */
    if (key && strchr(key, '.')) return json_path(j, key);
    return step(j, key);
}

const Json *json_path(const Json *j, const char *path) {
    if (!j || !path || !*path) return j;
    char buf[256];
    size_t n = strlen(path);
    if (n >= sizeof(buf)) return NULL;
    memcpy(buf, path, n + 1);

    const Json *cur = j;
    char *seg = buf;
    while (seg && *seg) {
        char *dot = strchr(seg, '.');
        if (dot) *dot = 0;
        cur = step(cur, seg);
        if (!cur) return NULL;
        seg = dot ? dot + 1 : NULL;
    }
    return cur;
}

/* ref 模式下按需解码字符串节点，缓存回节点里（下次直接返回）。
 * 注意：这会修改「逻辑上只读」的节点，但行为等价于惰性求值。 */
static const char *str_resolved(const Json *j) {
    if (!j || j->type != JSON_STR) return "";
    if (j->u.str.s) return j->u.str.s;
    if (!j->u.str.raw) return "";
    Json *m = (Json *)j;   /* 惰性缓存 */
    m->u.str.s = decode_string(j->u.str.raw, j->u.str.rawlen);
    if (!m->u.str.s) return "";
    m->u.str.len = strlen(m->u.str.s);
    return m->u.str.s;
}

const char *json_str_value(const Json *j) {
    if (!j) return "";
    if (j->type == JSON_STR) return str_resolved(j);
    if (j->type == JSON_NUM) {
        /* 数字转字符串不安全（生命周期），调用方应走 json_get_num */
        return "";
    }
    return "";
}

double json_num_value(const Json *j) {
    if (!j) return 0;
    if (j->type == JSON_NUM) return j->u.n.num;
    if (j->type == JSON_BOOL) return j->u.bo.b ? 1 : 0;
    return 0;
}

int json_bool_value(const Json *j) {
    if (!j) return 0;
    if (j->type == JSON_BOOL) return j->u.bo.b;
    if (j->type == JSON_NUM) return j->u.n.num != 0;
    return 0;
}

int json_str_raw(const Json *j, const char **raw, size_t *len) {
    if (raw) *raw = NULL;
    if (len) *len = 0;
    if (!j || j->type != JSON_STR || !j->u.str.raw) return 0;
    if (raw) *raw = j->u.str.raw;
    if (len) *len = j->u.str.rawlen;
    return 1;
}

char *json_unescape(const char *raw, size_t len) {
    if (!raw) return strdup("");
    char *s = decode_string(raw, len);
    return s ? s : strdup("");
}

const char *json_get_str(const Json *j, const char *path) {
    return json_str_value(json_path(j, path));
}

double json_get_num(const Json *j, const char *path) {
    return json_num_value(json_path(j, path));
}

int json_get_int(const Json *j, const char *path) {
    return (int)json_get_num(j, path);
}

int json_get_bool(const Json *j, const char *path) {
    return json_bool_value(json_path(j, path));
}

/* ---------- 序列化辅助 ---------- */

char *json_escape(const char *s) {
    if (!s) return strdup("");

    /* 扫描一遍统计需要转义的字符，按需分配（常见情况无需转义，只为原文 + 1） */
    size_t extra = 0, n = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++, n++) {
        switch (*p) {
        case '"': case '\\': case '\b': case '\f':
        case '\n': case '\r': case '\t':
            extra += 1;
            break;
        default:
            if (*p < 0x20) extra += 5;
            break;
        }
    }
    char *out = (char *)malloc(n + extra + 1);
    if (!out) return NULL;
    size_t k = 0;

    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
        case '"':  out[k++] = '\\'; out[k++] = '"';  break;
        case '\\': out[k++] = '\\'; out[k++] = '\\'; break;
        case '\b': out[k++] = '\\'; out[k++] = 'b';  break;
        case '\f': out[k++] = '\\'; out[k++] = 'f';  break;
        case '\n': out[k++] = '\\'; out[k++] = 'n';  break;
        case '\r': out[k++] = '\\'; out[k++] = 'r';  break;
        case '\t': out[k++] = '\\'; out[k++] = 't';  break;
        default:
            if (*p < 0x20) {
                /* 其余控制字符没有短转义形式，必须用 \u00XX（固定 6 字节） */
                static const char hexd[] = "0123456789abcdef";
                out[k++] = '\\';
                out[k++] = 'u';
                out[k++] = '0';
                out[k++] = '0';
                out[k++] = hexd[(unsigned)*p >> 4];
                out[k++] = hexd[(unsigned)*p & 0xF];
            } else {
                /* ASCII 可见字符与 UTF-8 多字节序列一律原样输出：
                 * JSON 允许直接出现 UTF-8，转义反而会让下游解析出错 */
                out[k++] = (char)*p;
            }
        }
    }
    out[k] = 0;
    return out;
}
