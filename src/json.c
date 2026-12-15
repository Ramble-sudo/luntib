/* json.c —— 递归下降 JSON 解析器实现
 * 设计取向：只读、零依赖、容错。解析失败时整个文档作废（不做部分恢复），
 * 因为数据都来自我们自己的 JS 引擎，格式是可信的。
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
        struct { char *s; size_t len; } str;
        struct {
            struct Json **items;
            char **keys;       /* 仅对象使用 */
            int count;
        } coll;
    } u;
};

typedef struct {
    const char *p;
    const char *start;
    char *err;
    size_t errlen;
    int failed;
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

/* 追加原始字节（输入已是 UTF-8，不能再编码一次） */
static void put_byte(char **out, size_t *cap, size_t *len, char c) {
    if (*len + 2 > *cap) {
        size_t nc = (*cap ? *cap * 2 : 32);
        while (nc < *len + 2) nc *= 2;
        char *nb = (char *)realloc(*out, nc);
        if (!nb) return;
        *out = nb;
        *cap = nc;
    }
    (*out)[(*len)++] = c;
}

/* 把 UTF-16 码点写到 UTF-8 缓冲（仅用于 \uXXXX 解码结果） */
static void put_utf8(char **out, size_t *cap, size_t *len, unsigned cp) {
    char buf[4];
    size_t n;
    if (cp < 0x80) {
        buf[0] = (char)cp; n = 1;
    } else if (cp < 0x800) {
        buf[0] = (char)(0xC0 | (cp >> 6));
        buf[1] = (char)(0x80 | (cp & 0x3F)); n = 2;
    } else if (cp < 0x10000) {
        buf[0] = (char)(0xE0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F)); n = 3;
    } else {
        buf[0] = (char)(0xF0 | (cp >> 18));
        buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[3] = (char)(0x80 | (cp & 0x3F)); n = 4;
    }
    if (*len + n + 1 > *cap) {
        size_t nc = (*cap ? *cap * 2 : 32);
        while (nc < *len + n + 1) nc *= 2;
        char *nb = (char *)realloc(*out, nc);
        if (!nb) return;
        *out = nb;
        *cap = nc;
    }
    memcpy(*out + *len, buf, n);
    *len += n;
}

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

/* 解析字符串（ps->p 指向开引号），返回 malloc 的 UTF-8 串 */
static char *parse_string_raw(Parser *ps, size_t *outlen) {
    if (*ps->p != '"') { set_err(ps, "字符串缺少开引号"); return NULL; }
    ps->p++;

    char *out = NULL;
    size_t cap = 0, len = 0;

    while (*ps->p && *ps->p != '"') {
        unsigned char c = (unsigned char)*ps->p;
        if (c == '\\') {
            ps->p++;
            switch (*ps->p) {
            case '"':  put_byte(&out, &cap, &len, '"');  ps->p++; break;
            case '\\': put_byte(&out, &cap, &len, '\\'); ps->p++; break;
            case '/':  put_byte(&out, &cap, &len, '/');  ps->p++; break;
            case 'b':  put_byte(&out, &cap, &len, '\b'); ps->p++; break;
            case 'f':  put_byte(&out, &cap, &len, '\f'); ps->p++; break;
            case 'n':  put_byte(&out, &cap, &len, '\n'); ps->p++; break;
            case 'r':  put_byte(&out, &cap, &len, '\r'); ps->p++; break;
            case 't':  put_byte(&out, &cap, &len, '\t'); ps->p++; break;
            case 'u': {
                unsigned cp = 0;
                if (!hex4(ps->p + 1, &cp)) { set_err(ps, "\\u 转义格式错误"); free(out); return NULL; }
                ps->p += 5;
                /* 代理对：高位 D800-DBFF 后必须跟低位 DC00-DFFF */
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    if (ps->p[0] == '\\' && ps->p[1] == 'u') {
                        unsigned lo = 0;
                        if (hex4(ps->p + 2, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            ps->p += 6;
                        } else {
                            cp = 0xFFFD;   /* 孤立高位代理，替换字符 */
                        }
                    } else {
                        cp = 0xFFFD;
                    }
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    cp = 0xFFFD;           /* 孤立低位代理 */
                }
                put_utf8(&out, &cap, &len, cp);
                break;
            }
            default:
                set_err(ps, "未知的转义字符");
                free(out);
                return NULL;
            }
        } else {
            put_byte(&out, &cap, &len, (char)c);
            ps->p++;
        }
    }

    if (*ps->p != '"') { set_err(ps, "字符串未闭合"); free(out); return NULL; }
    ps->p++;

    if (!out) { out = (char *)malloc(1); if (out) out[0] = 0; len = 0; }
    else if (len + 1 > cap) {
        char *nb = (char *)realloc(out, len + 1);
        if (nb) out = nb;
    }
    if (out) out[len] = 0;
    if (outlen) *outlen = len;
    return out;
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

    skip_ws(ps);
    if (*ps->p == ']') { ps->p++; return arr; }

    for (;;) {
        Json *item = parse_value(ps, depth + 1);
        if (!item) { json_free(arr); return NULL; }

        Json **ni = (Json **)realloc(arr->u.coll.items,
                                    sizeof(Json *) * (size_t)(arr->u.coll.count + 1));
        if (!ni) { json_free(item); json_free(arr); set_err(ps, "内存不足"); return NULL; }
        arr->u.coll.items = ni;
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

    skip_ws(ps);
    if (*ps->p == '}') { ps->p++; return obj; }

    for (;;) {
        skip_ws(ps);
        size_t klen = 0;
        char *key = parse_string_raw(ps, &klen);
        if (!key) { json_free(obj); return NULL; }

        skip_ws(ps);
        if (*ps->p != ':') { set_err(ps, "缺少冒号"); free(key); json_free(obj); return NULL; }
        ps->p++;

        Json *val = parse_value(ps, depth + 1);
        if (!val) { free(key); json_free(obj); return NULL; }

        int n = obj->u.coll.count;
        Json **ni = (Json **)realloc(obj->u.coll.items, sizeof(Json *) * (size_t)(n + 1));
        if (!ni) { free(key); json_free(val); json_free(obj); set_err(ps, "内存不足"); return NULL; }
        obj->u.coll.items = ni;

        char **nk = (char **)realloc(obj->u.coll.keys, sizeof(char *) * (size_t)(n + 1));
        if (!nk) { free(key); json_free(val); json_free(obj); set_err(ps, "内存不足"); return NULL; }
        obj->u.coll.keys = nk;

        obj->u.coll.keys[n] = key;
        obj->u.coll.items[n] = val;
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
    case '"': {
        size_t len = 0;
        char *s = parse_string_raw(ps, &len);
        if (!s) return NULL;
        Json *j = new_node(JSON_STR);
        if (!j) { free(s); return NULL; }
        j->u.str.s = s;
        j->u.str.len = len;
        return j;
    }
    case 't': return parse_literal(ps, "true", JSON_BOOL, 1);
    case 'f': return parse_literal(ps, "false", JSON_BOOL, 0);
    case 'n': return parse_literal(ps, "null", JSON_NULL, 0);
    case 0:   set_err(ps, "文档意外结束"); return NULL;
    default:  return parse_number(ps);
    }
}

/* ---------- 对外接口 ---------- */

Json *json_parse(const char *text, char *err, size_t errlen) {
    if (!text) {
        if (err && errlen) snprintf(err, errlen, "输入为空");
        return NULL;
    }
    Parser ps = { text, text, err, errlen, 0 };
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
    if (j->type == JSON_STR) return (int)j->u.str.len;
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

const char *json_str_value(const Json *j) {
    if (!j) return "";
    if (j->type == JSON_STR) return j->u.str.s ? j->u.str.s : "";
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

    /* 最坏情况每个字节都要变成 \u00XX（6 字节），先按 6 倍留够 */
    size_t cap = strlen(s) * 6 + 1;
    char *out = (char *)malloc(cap);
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
                /* 其余控制字符没有短转义形式，必须用 \u00XX */
                k += (size_t)snprintf(out + k, cap - k, "\\u%04x", *p);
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
