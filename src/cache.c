/* cache.c —— Cal.info 结果缓存
 *
 * 为什么需要：Cal.info（寿星天文历 + 藏历换算）单次约 10ms，
 * 而月历视图要算 42 格、nextList 要扫 90 天，不去重就是秒级卡顿。
 *
 * 做法：在 JS 侧包一层带 LRU 的 Cal.info。缓存键用 YYYY-MM-DD，
 * 命中直接返回，未命中才走原函数。缓存挂在 window 上，随引擎生命周期存在。
 */
#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 这段 JS 在 5 个历法模块加载完之后执行，用 memo 替换 Cal.info。 */
const char *CACHE_JS =
    "(function(){\n"
    "  if (window.__calInfoMemo) return;\n"
    "  var MAX = 900;                    // 覆盖三年多，够翻月与90天扫描\n"
    "  var map = Object.create(null);\n"
    "  var order = [];                   // 简单 FIFO，够用\n"
    "  var orig = Cal.info;\n"
    "  function key(d) {\n"
    "    return d.getFullYear() + '-' + (d.getMonth()+1) + '-' + d.getDate();\n"
    "  }\n"
    "  function memo(date) {\n"
    "    var k = key(date);\n"
    "    var hit = map[k];\n"
    "    if (hit !== undefined) return hit;\n"
    "    // 统一到当天零点，避免时分秒不同导致键不同\n"
    "    var dt = new Date(date.getFullYear(), date.getMonth(), date.getDate());\n"
    "    var v = orig(dt);\n"
    "    map[k] = v;\n"
    "    order.push(k);\n"
    "    if (order.length > MAX) {\n"
    "      var old = order.shift();\n"
    "      delete map[old];\n"
    "    }\n"
    "    return v;\n"
    "  }\n"
    "  Cal.info = memo;\n"
    "  window.__calInfoMemo = memo;\n"
    "})();\n";

/* 预热指定月份：把该月及前后各一周的历法一次算好缓存。
 * 用于启动时后台预热"当前月"，以及翻月前预取相邻月。 */
const char *WARMUP_JS =
    "(function(y, m){\n"
    "  var base = new Date(y, m - 1, 1);\n"
    "  var last = new Date(y, m, 0).getDate();\n"
    "  for (var i = -7; i <= last + 7; i++) {\n"
    "    Cal.info(new Date(base.getFullYear(), base.getMonth(), base.getDate() + i));\n"
    "  }\n"
    "})";

/* 缓存统计，用于调试与测试 */
const char *CACHE_STATS_JS =
    "(function(){ return window.__calInfoMemo ? 'on' : 'off'; })()";
