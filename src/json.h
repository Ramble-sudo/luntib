/* json.h —— 轻量 JSON 解析器（只读，无序列化）
 *
 * 为什么不直接用 strstr 取字段：JS 侧的 JSON 里中文名、嵌套对象、
 * 数组元素都可能让字符串匹配错位（之前就踩过"近期节日"全部为空）。
 * 这里提供一个真正的递归下降解析器，几十 KB 数据毫无压力。
 *
 * 用法：
 *   Json *j = json_parse(text, &err);
 *   const char *name = json_get_str(j, "today.name");
 *   double n = json_get_num(j, "upcoming.0.days");
 *   int cnt = json_len(json_get(j, "upcoming"));
 *   json_free(j);
 */
#ifndef LTC_JSON_H
#define LTC_JSON_H

#include <stddef.h>

typedef enum {
    JSON_NULL = 0,
    JSON_BOOL,
    JSON_NUM,
    JSON_STR,
    JSON_ARR,
    JSON_OBJ
} JsonType;

typedef struct Json Json;

/* 解析。成功返回根节点；失败返回 NULL 并把错误描述写入 err（可为 NULL）。 */
Json *json_parse(const char *text, char *err, size_t errlen);

/* 零拷贝解析：内部不复制 text，字符串切片直接引用 text。
 * 调用方必须保证 text 在 Json 存活期间保持有效且不被修改。
 * 配合 json_str_raw() 使用，可让大配置里的长字符串按需解码。 */
Json *json_parse_ref(const char *text, char *err, size_t errlen);

void json_free(Json *j);

/* 取字符串节点在源文本里的原始片段（含转义、不含两侧引号）。
 * 节点不是字符串时返回 0（假）。返回的指针生命周期同所属 Json
 * （json_parse_ref 时即调用方传入的 text）。 */
int json_str_raw(const Json *j, const char **raw, size_t *len);

/* 把一段 JSON 字符串内容（不含引号，可含转义）反转义成普通 UTF-8 字符串。
 * 返回 malloc 字符串，调用方 free；不会返回 NULL（失败时返回空串）。 */
char *json_unescape(const char *raw, size_t len);

JsonType json_type(const Json *j);

/* 取子节点：对象按 key，数组按数字下标（"0"、"1"…）。找不到返回 NULL。 */
const Json *json_get(const Json *j, const char *key);

/* 按路径取值，路径用 '.' 分隔，例如 "lunar.dayLabel"、"upcoming.0.name"。
 * 路径中的数字段在数组上按下标解析。 */
const Json *json_path(const Json *j, const char *path);

/* 便捷取值：类型不符或不存在时返回给定的默认值。
 * 返回的字符串指向内部存储，随 Json 一起释放，不要 free。 */
const char *json_get_str(const Json *j, const char *path);
double json_get_num(const Json *j, const char *path);
int json_get_bool(const Json *j, const char *path);
int json_get_int(const Json *j, const char *path);

/* 直接对节点取值（不解析路径） */
const char *json_str_value(const Json *j);
double json_num_value(const Json *j);
int json_bool_value(const Json *j);

/* 数组/对象元素个数 */
int json_len(const Json *j);

/* 按下标取数组元素，越界返回 NULL */
const Json *json_at(const Json *j, int index);

/* 对象遍历：返回第 index 个键名（NULL 表示越界），值用 json_value_at 取 */
const char *json_key_at(const Json *j, int index);
const Json *json_value_at(const Json *j, int index);

/* 把任意 UTF-8 字符串转义成可安全嵌入 JSON 双引号内的形式。
 * 返回 malloc 字符串，调用方 free。
 *
 * 为什么不直接用 g_strescape：它会把非 ASCII 字节转成八进制（\346\265\213），
 * 而 JSON 只认 \" \\ \/ \b \f \n \r \t \uXXXX。八进制转义会让 JSON.parse 报错，
 * 中文节日名因此整条被丢弃。这里按 JSON 规则转义，中文原样保留。 */
char *json_escape(const char *s);

#endif /* LTC_JSON_H */
