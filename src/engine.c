/* engine.c —— 农历/藏历/节日引擎的 Duktape 桥接实现 */
#include "engine.h"
#include "embedded_js.h"
#include <duktape.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

struct Engine {
    duk_context *ctx;
    char *store_path;   /* localStorage 持久化文件 */
    /* 注意：Duktape 上下文不可重入。本程序所有 engine_* 调用都在 GTK 主线程，
     * 后台"预热"也是通过 g_idle_add 分片跑在主线程，因此无需加锁。 */
};

/* ---------- 工具 ---------- */
static char *read_text_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    buf[got] = 0;
    fclose(f);
    return buf;
}

/* 取栈顶的字符串并复制一份（malloc），然后弹栈 */
static char *take_string(duk_context *ctx) {
    const char *s = duk_safe_to_string(ctx, -1);
    char *copy = strdup(s ? s : "");
    duk_pop(ctx);
    return copy;
}

/* 压入函数源码并编译，函数留在栈顶（前置声明） */
static int push_fn(duk_context *ctx, const char *src);

/* 加载一段 JS 字符串常量，求值后弹栈 */
static int eval_embedded(duk_context *ctx, const char *src, const char *label) {
    duk_push_string(ctx, src);
    if (duk_peval(ctx) != 0) {
        fprintf(stderr, "[engine] %s 加载失败: %s\n", label, duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return 1;
    }
    duk_pop(ctx);
    return 0;
}

/* 公共 JS 片段：把某天命中的节日整理成对外结构（_festMap）。
 * kind 过滤：'show' 排除节气（节气在界面另外一行显示）；'all' 全要。
 * 同一节日（alias/dup/同名同日历）在当天只保留一条高优先级，避免重复。 */
#define JS_FEST_MAP \
    "  function festMap(info, kind){\n" \
    "    var raw = Festivals.festivalsOn(info);\n" \
    "    var out = [];\n" \
    "    for (var i = 0; i < raw.length; i++) {\n" \
    "      var f = raw[i];\n" \
    "      if (kind !== 'all' && f.calendar === 'jieqi') continue;\n" \
    "      var dup = false;\n" \
    "      for (var j = 0; j < out.length; j++) {\n" \
    "        var g = out[j];\n" \
    "        if (g.id && f.id && g.id === f.id) { dup = true; break; }\n" \
    "        if (g.calendar === f.calendar && (g.name === f.name || g.short === f.short)) { dup = true; break; }\n" \
    "      }\n" \
    "      if (dup) continue;\n" \
    "      /* 同名节日已在前面出现（不同日历或同类别名）：只保留先出现的高优先级一条 */\n" \
    "      for (var k = 0; k < out.length; k++) {\n" \
    "        if (out[k].name === f.name) { dup = true; break; }\n" \
    "      }\n" \
    "      if (dup) continue;\n" \
    "      out.push({ id: f.id, name: f.name, short: f.short, calendar: f.calendar,\n" \
    "                 level: f.level, custom: !!f.custom, type: f.type || '',\n" \
    "                 icon: f.icon || '', intro: f.intro || '', category: f.category || '',\n" \
    "                 quiet: !!f.quiet });\n" \
    "    }\n" \
    "    return out;\n" \
    "  }\n"

/* ---------- 初始化 ---------- */
Engine *engine_new(const char *config_dir) {
    /* 确保配置目录存在 */
    mkdir(config_dir, 0700);

    Engine *e = (Engine *)calloc(1, sizeof(Engine));
    if (!e) return NULL;
    size_t plen = strlen(config_dir) + 64;
    e->store_path = (char *)malloc(plen);
    snprintf(e->store_path, plen, "%s/store.json", config_dir);

    e->ctx = duk_create_heap_default();
    if (!e->ctx) { fprintf(stderr, "[engine] 无法创建 Duktape 堆\n"); engine_free(e); return NULL; }
    duk_context *ctx = e->ctx;

    /* 1) 垫片：window、localStorage（内容来自持久化文件） */
    char *stored = read_text_file(e->store_path);
    if (!stored) stored = strdup("{}");
    /* 用 eval 设置 window 指向全局对象（Duktape 2.7 无 globalThis，
     * 但顶层 eval 中 this 就是全局对象） */
    if (duk_peval_string(ctx, "window = this; this.window = this;") != 0) {
        fprintf(stderr, "[engine] window 垫片失败: %s\n", duk_safe_to_string(ctx, -1));
    }
    duk_pop(ctx);

    /* 从持久化文件恢复存储对象：把 JSON 存进 __store 全局变量 */
    if (push_fn(ctx,
        "(function(raw){\n"
        "  var obj;\n"
        "  try { obj = JSON.parse(raw); } catch (err) { obj = {}; }\n"
        "  if (typeof obj !== 'object' || obj === null) obj = {};\n"
        "  window.__store = obj;\n"
        "  window.localStorage = {\n"
        "    getItem: function(k){ return Object.prototype.hasOwnProperty.call(obj,k) ? obj[k] : null; },\n"
        "    setItem: function(k,v){ obj[k] = String(v); },\n"
        "    removeItem: function(k){ delete obj[k]; }\n"
        "  };\n"
        "})") != 0) { fprintf(stderr,"[engine] push_fn failed: %s\n", duk_safe_to_string(ctx,-1)); duk_pop(ctx); }
    duk_push_string(ctx, stored);
    if (duk_pcall(ctx, 1) != 0) {
        fprintf(stderr, "[engine] 垫片初始化失败: %s\n", duk_safe_to_string(ctx, -1));
    }
    duk_pop(ctx);
    free(stored);

    /* 2) 依次加载历法 JS（顺序不可调换） */
    if (eval_embedded(ctx, JS_LUNAR, "lunar.js") ||
        eval_embedded(ctx, JS_TIBETAN_DATA, "tibetan-data.js") ||
        eval_embedded(ctx, JS_TIBETAN, "tibetan.js") ||
        eval_embedded(ctx, JS_CALENDAR_CORE, "calendar-core.js") ||
        eval_embedded(ctx, JS_FESTIVALS, "festivals.js")) {
        engine_free(e);
        return NULL;
    }

    /* 3) 给 Cal.info 加缓存：单日计算约 10ms，月历/90天扫描不去重会卡到秒级 */
    extern const char *CACHE_JS;
    if (eval_embedded(ctx, CACHE_JS, "cache.js")) {
        engine_free(e);
        return NULL;
    }

    /* 4) 公共节日映射函数 */
    if (eval_embedded(ctx,
        "(function(){\n" JS_FEST_MAP "  window.__festMap = festMap;\n})()",
        "festMap")) {
        engine_free(e);
        return NULL;
    }

    return e;
}

void engine_free(Engine *e) {
    if (!e) return;
    if (e->ctx) duk_destroy_heap(e->ctx);
    free(e->store_path);
    free(e);
}

int engine_save_store(Engine *e) {
    if (!e) return -1;
    duk_context *ctx = e->ctx;
    if (duk_peval_string(ctx, "JSON.stringify(__store)") != 0) {
        duk_pop(ctx);
        return -1;
    }
    const char *json = duk_get_string(ctx, -1);
    FILE *f = fopen(e->store_path, "wb");
    if (f) {
        fwrite(json, 1, strlen(json), f);
        fclose(f);
    }
    duk_pop(ctx);
    return f ? 0 : -1;
}

/* ---------- 取数 ---------- */

/* 悬浮提示文本：多行，供 GTK tooltip 显示 */
char *engine_tooltip_text(Engine *e) {
    if (!e) return strdup("");
    static const char *JS =
        "(function(){\n"
        "  var d = new Date();\n"
        "  var info = Cal.info(d);\n"
        "  var L = info.lunar, T = info.tibetan;\n"
        "  var WD = ['日','一','二','三','四','五','六'];\n"
        "  var lines = [];\n"
        "  lines.push(d.getFullYear()+'年'+(d.getMonth()+1)+'月'+d.getDate()+'日 周'+WD[d.getDay()]);\n"
        "  lines.push('农历 ' + (L.yearGanZhi||'') + (L.zodiac||'') + '年 ' + L.monthLabel + L.dayLabel\n"
        "    + ((L.jieQi && Festivals.jieqiVisible(L.jieQi)) ? ' · ' + L.jieQi : ''));\n"
        "  if (T) lines.push('藏历 ' + (T.rabByung||'') + '绕迥' + (T.yearName||'') + ' ' + (T.monthTheme||'') + '月' + T.dayLabel);\n"
        "  var allF = __festMap(info, 'show');\n"
        "  var loudF = allF.filter(function(f){ return !f.quiet; });\n"
        "  var fs = loudF.length ? loudF : allF.slice(0, 1);\n"
        "  lines.push(fs.length ? ('今日节日 ' + fs.map(function(f){return f.name;}).join('、')) : '今日节日 无');\n"
        "  var nx = Festivals.nextList(d, 30);\n"
        "  for (var i = 0; i < nx.length; i++) {\n"
        "    var r = nx[i].rule;\n"
        "    if (r.calendar === 'jieqi' && !Festivals.jieqiVisible(r.name)) continue;\n"
        "    if (r.calendar === 'jieqi') continue;\n"
        "    if (r.level === 'quiet') continue;\n"
        "    lines.push('近期 ' + r.name + ' · ' + (nx[i].daysLeft===0?'今天':nx[i].daysLeft+'天后'));\n"
        "    break;\n"
        "  }\n"
        "  return lines.join('\\n');\n"
        "})()";
    if (duk_peval_string(e->ctx, JS) != 0) {
        fprintf(stderr, "[engine] tooltip 取数失败: %s\n", duk_safe_to_string(e->ctx, -1));
        duk_pop(e->ctx);
        return strdup("历法数据读取失败");
    }
    return take_string(e->ctx);
}

/* 面板完整数据 JSON */
char *engine_panel_json(Engine *e) {
    if (!e) return strdup("{}");
    static const char *JS =
        "(function(){\n"
        "  var d = new Date();\n"
        "  var info = Cal.info(d);\n"
        "  var L = info.lunar, T = info.tibetan;\n"
        "  var WD = ['周日','周一','周二','周三','周四','周五','周六'];\n"
        "  var mFirst = new Date(d.getFullYear(), d.getMonth(), 1);\n"
        "  var mLast = new Date(d.getFullYear(), d.getMonth()+1, 0);\n"
        "  var fInfo = Cal.info(mFirst), lInfo = Cal.info(mLast);\n"
        "  function range(a,b){ if(!a&&!b) return ''; if(!b||a===b) return a||b; return a+' — '+b; }\n"
        "  var allTodayFs = __festMap(info, 'show');\n"
        "  var loudTodayFs = allTodayFs.filter(function(f){ return !f.quiet; });\n"
        "  var todayFs = loudTodayFs.length ? loudTodayFs : allTodayFs.slice(0, 1);\n"
        "  var allNext = Festivals.nextList(d, 60);\n"
        "  var upcoming = [];\n"
        "  for (var i = 0; i < allNext.length && upcoming.length < 12; i++) {\n"
        "    var r = allNext[i].rule;\n"
        "    if (r.calendar === 'jieqi') continue;\n"
        "    if (r.level === 'quiet') continue;\n"
        "    upcoming.push(allNext[i]);\n"
        "  }\n"
        "  return JSON.stringify({\n"
        "    solar: d.getFullYear()+'年'+(d.getMonth()+1)+'月'+d.getDate()+'日',\n"
        "    weekday: WD[d.getDay()],\n"
        "    lunarYear: (L.yearGanZhi||'')+(L.zodiac||'')+'年',\n"
        "    lunarMonthRange: range(fInfo.lunar.monthLabel, lInfo.lunar.monthLabel),\n"
        "    lunarDay: L.monthLabel + L.dayLabel,\n"
        "    ganZhi: (L.yearGanZhi||'')+'年 · '+(L.monthGanZhi||'')+'月 · '+(L.dayGanZhi||'')+'日',\n"
        "    jieQi: Festivals.jieqiVisible(L.jieQi) ? (L.jieQi || '') : '',\n"
        "    nextJieQi: L.nextJieQi ? (L.nextJieQi.name+'（'+(function(s){var p=s.split('-');return (+p[1])+'月'+(+p[2])+'日';})(L.nextJieQi.date)+'）') : '',\n"
        "    tibetanYear: T ? ((T.rabByung||'')+'绕迥'+(T.yearName||'')) : '',\n"
        "    tibetanMonthRange: (fInfo.tibetan&&lInfo.tibetan) ? (fInfo.tibetan.monthLabel+'月 — '+lInfo.tibetan.monthLabel+'月') : '',\n"
        "    tibetanDay: T ? ((T.monthTheme||'')+'月'+T.dayLabel) : '',\n"
        "    tibetanFlags: T ? [T.monthLeap?'闰月':'', T.dayLeap?'闰日':'', T.dayMiss?'缺日':''].filter(Boolean).join(' · ') : '',\n"
        "    todayFestivals: todayFs.map(function(f){ return { name: f.name, calendar: f.calendar,\n"
        "      category: f.category || '', custom: !!f.custom, type: f.type || '', icon: f.icon || '' }; }),\n"
        "    upcoming: upcoming.map(function(r){\n"
        "      return { name: r.rule.name, calendar: r.rule.calendar,\n"
        "               category: r.rule.category || '', type: r.rule.type || '',\n"
        "               custom: !!r.rule.custom,\n"
        "               days: r.daysLeft, date: r.targetDate.getMonth()+1+'/'+r.targetDate.getDate() };\n"
        "    }),\n"
        "    yi: (info.yi||[]).slice(0,6), ji: (info.ji||[]).slice(0,6)\n"
        "  });\n"
        "})()";
    if (duk_peval_string(e->ctx, JS) != 0) {
        fprintf(stderr, "[engine] panel 取数失败: %s\n", duk_safe_to_string(e->ctx, -1));
        duk_pop(e->ctx);
        return strdup("{}");
    }
    return take_string(e->ctx);
}

/* ---------- 节日管理 ---------- */
char *engine_custom_list(Engine *e) {
    if (!e) return strdup("[]");
    if (duk_peval_string(e->ctx, "JSON.stringify(Festivals.getCustom())") != 0) {
        duk_pop(e->ctx); return strdup("[]");
    }
    return take_string(e->ctx);
}

/* 求值一段函数表达式，函数留在栈顶；失败返回 1 */
static int push_fn(duk_context *ctx, const char *src) {
    return duk_peval_string(ctx, src);   /* 成功时栈顶为求值结果（函数） */
}

char *engine_custom_add(Engine *e, const char *rule_json) {
    if (!e) return strdup("引擎未初始化");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx,
        "(function(raw){\n"
        "  var rule = JSON.parse(raw);\n"
        "  rule.enabled = true; rule.level = 'custom';\n"
        "  if (!rule.icon) rule.icon = rule.type === 'memorial' ? 'memorial' : 'birthday';\n"
        "  Festivals.addRule(rule);\n"
        "})") != 0) return take_string(ctx);
    duk_push_string(ctx, rule_json);
    if (duk_pcall(ctx, 1) != 0) { char *m = take_string(ctx); return m; }
    duk_pop(ctx);
    engine_save_store(e);
    return NULL;
}

char *engine_custom_update(Engine *e, const char *id, const char *patch_json) {
    if (!e) return strdup("引擎未初始化");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx,
        "(function(id, raw){\n"
        "  Festivals.updateRule(id, JSON.parse(raw));\n"
        "})") != 0) return take_string(ctx);
    duk_push_string(ctx, id);
    duk_push_string(ctx, patch_json);
    if (duk_pcall(ctx, 2) != 0) { char *m = take_string(ctx); return m; }
    duk_pop(ctx);
    engine_save_store(e);
    return NULL;
}

char *engine_custom_remove(Engine *e, const char *id) {
    if (!e) return strdup("引擎未初始化");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx, "(function(id){ Festivals.removeRule(id); })") != 0) return take_string(ctx);
    duk_push_string(ctx, id);
    if (duk_pcall(ctx, 1) != 0) { char *m = take_string(ctx); return m; }
    duk_pop(ctx);
    engine_save_store(e);
    return NULL;
}

char *engine_builtin_toggle(Engine *e, const char *id, int off) {
    if (!e) return strdup("引擎未初始化");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx, "(function(id, off){ Festivals.setDisabled(id, !!off); })") != 0) return take_string(ctx);
    duk_push_string(ctx, id);
    duk_push_boolean(ctx, off ? 1 : 0);
    if (duk_pcall(ctx, 2) != 0) { char *m = take_string(ctx); return m; }
    duk_pop(ctx);
    engine_save_store(e);
    return NULL;
}

/* 给内置节日配置提醒（提前天数/时刻/语句/重复）。patch_json 为 NULL 或
 * 空串表示清除覆盖、恢复内置默认。返回 NULL 表示成功。 */
char *engine_builtin_set_remind(Engine *e, const char *id, const char *patch_json) {
    if (!e) return strdup("引擎未初始化");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx,
        "(function(id, raw){\n"
        "  if (raw === null || raw === undefined || raw === '')\n"
        "    Festivals.clearBuiltinRemind(id);\n"
        "  else\n"
        "    Festivals.setBuiltinRemind(id, JSON.parse(raw));\n"
        "})") != 0) return take_string(ctx);
    duk_push_string(ctx, id ? id : "");
    if (patch_json && patch_json[0]) duk_push_string(ctx, patch_json);
    else duk_push_string(ctx, "");
    if (duk_pcall(ctx, 2) != 0) { char *m = take_string(ctx); return m; }
    duk_pop(ctx);
    engine_save_store(e);
    return NULL;
}

/* 预览某个节日规则的下几次日期（用于「提醒预览」）。
 * 规则匹配逻辑统一在 festivals.js 的 Festivals.preview 里实现
 * （支持节气 / 多日期 / 大小月 / 按月列表 / 整月 / 藏历多月）。
 * 返回 JSON：{ dates: [ { date:"YYYY-MM-DD", daysLeft:n } ...最多 4 个 ] }
 * 或 { dates: [] }。 */
char *engine_rule_preview_json(Engine *e, const char *rule_json, const char *from_ymd) {
    if (!e) return strdup("{\"dates\":[]}");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx,
        "(function(raw, fromYmd){\n"
        "  return JSON.stringify(Festivals.preview(raw, fromYmd || ''));\n"
        "})") != 0) { duk_pop(ctx); return strdup("{\"dates\":[]}"); }
    duk_push_string(ctx, rule_json ? rule_json : "{}");
    duk_push_string(ctx, from_ymd ? from_ymd : "");
    if (duk_pcall(ctx, 2) != 0) {
        fprintf(stderr, "[engine] preview 失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("{\"dates\":[]}");
    }
    return take_string(ctx);
}

/* ---------- 完整界面所需接口 ---------- */

/* 月历/周历每天命中的节日统一编码成对象数组：
 * { name, short, calendar, level, custom, type, icon, category, quiet }。
 * 节气已由 jieQi 字段单独携带，这里只含节日/节庆。 */

/* 取某月整月数据。每日历法由 Cal.info 逐日计算，一次取整月比逐日取快得多。 */
char *engine_month_json(Engine *e, int year, int month) {
    if (!e) return strdup("{}");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx,
        "(function(y, m){\n"
        "  function pad(n){ return n < 10 ? '0' + n : '' + n; }\n"
        "  var first = new Date(y, m - 1, 1);\n"
        "  var last = new Date(y, m, 0);\n"
        "  var n = last.getDate();\n"
        "  var today = new Date();\n"
        "  var out = [];\n"
        "  for (var d = 1; d <= n; d++) {\n"
        "    var dt = new Date(y, m - 1, d);\n"
        "    var info = Cal.info(dt);\n"
        "    var L = info.lunar, T = info.tibetan;\n"
        "    var fs = __festMap(info, 'show').map(function(f){\n"
        "      return { name: f.name, short: f.short, calendar: f.calendar,\n"
        "               level: f.level, custom: !!f.custom, type: f.type || '', icon: f.icon || '',\n"
        "               category: f.category || '', quiet: !!f.quiet };\n"
        "    });\n"
        "    var jqvis = L.jieQi && Festivals.jieqiVisible(L.jieQi);\n"
        "    out.push({\n"
        "      d: d,\n"
        "      weekday: dt.getDay(),\n"
        "      key: dt.getFullYear() + '-' + pad(dt.getMonth()+1) + '-' + pad(d),\n"
        "      isToday: (dt.getFullYear() === today.getFullYear() &&\n"
        "                dt.getMonth() === today.getMonth() &&\n"
        "                dt.getDate() === today.getDate()),\n"
        "      lunarDay: L.day,\n"
        "      lunarShort: L.short,\n"
        "      lunarMonthLabel: L.monthLabel,\n"
        "      lunarLeap: !!L.leap,\n"
        "      tibetanDay: T ? T.day : 0,\n"
        "      tibetanShort: T ? (T.dayLabel) : '',\n"
        "      tibetanMonthTheme: T ? T.monthTheme : '',\n"
        "      jieQi: jqvis ? L.jieQi : '',\n"
        "      festivals: fs\n"
        "    });\n"
        "  }\n"
        "  return JSON.stringify({\n"
        "    year: y, month: m, daysInMonth: n,\n"
        "    firstWeekday: first.getDay(),\n"
        "    days: out\n"
        "  });\n"
        "})") != 0) {
        fprintf(stderr, "[engine] month 取数失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("{}");
    }
    duk_push_int(ctx, year);
    duk_push_int(ctx, month);
    if (duk_pcall(ctx, 2) != 0) {
        fprintf(stderr, "[engine] month 调用失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("{}");
    }
    return take_string(ctx);
}

/* 取从 y-m-d 起连续 span 天的摘要（周视图 / 日视图共用）。
 * 每天结构与 month 接口一致，额外带 year/month，方便跨月判断。 */
char *engine_range_json(Engine *e, int year, int month, int day, int span) {
    if (!e) return strdup("{\"days\":[]}");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx,
        "(function(y, m, d, span){\n"
        "  var base = new Date(y, m - 1, d);\n"
        "  var today = new Date();\n"
        "  function pad(n){ return n < 10 ? '0' + n : '' + n; }\n"
        "  var out = [];\n"
        "  for (var i = 0; i < span; i++) {\n"
        "    var dt = new Date(base.getFullYear(), base.getMonth(), base.getDate() + i);\n"
        "    var info = Cal.info(dt);\n"
        "    var L = info.lunar, T = info.tibetan;\n"
        "    var fs = __festMap(info, 'show').map(function(f){\n"
        "      return { name: f.name, short: f.short, calendar: f.calendar,\n"
        "               level: f.level, custom: !!f.custom, type: f.type || '', icon: f.icon || '',\n"
        "               category: f.category || '', quiet: !!f.quiet };\n"
        "    });\n"
        "    var jqvis = L.jieQi && Festivals.jieqiVisible(L.jieQi);\n"
        "    out.push({\n"
        "      d: dt.getDate(),\n"
        "      month: dt.getMonth() + 1,\n"
        "      year: dt.getFullYear(),\n"
        "      weekday: dt.getDay(),\n"
        "      key: dt.getFullYear()+'-'+pad(dt.getMonth()+1)+'-'+pad(dt.getDate()),\n"
        "      isToday: (dt.getFullYear()===today.getFullYear() &&\n"
        "                dt.getMonth()===today.getMonth() && dt.getDate()===today.getDate()),\n"
        "      lunarDay: L.day,\n"
        "      lunarShort: L.short,\n"
        "      lunarMonthLabel: L.monthLabel,\n"
        "      lunarLeap: !!L.leap,\n"
        "      tibetanDay: T ? T.day : 0,\n"
        "      tibetanShort: T ? (T.dayLabel) : '',\n"
        "      tibetanMonthTheme: T ? T.monthTheme : '',\n"
        "      jieQi: jqvis ? L.jieQi : '',\n"
        "      festivals: fs\n"
        "    });\n"
        "  }\n"
        "  return JSON.stringify({ days: out });\n"
        "})") != 0) {
        fprintf(stderr, "[engine] range 取数失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("{\"days\":[]}");
    }
    duk_push_int(ctx, year);
    duk_push_int(ctx, month);
    duk_push_int(ctx, day);
    duk_push_int(ctx, span);
    if (duk_pcall(ctx, 4) != 0) {
        fprintf(stderr, "[engine] range 调用失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("{\"days\":[]}");
    }
    return take_string(ctx);
}

/* 今天到期需要提醒的节日。用 Festivals.upcoming 找 daysLeft==0 的命中项，
 * 把每条规则的提醒配置（时刻/语句/重复）透传出来供托盘定时器使用。
 * 节气也作为内置节日参与提醒（calendar=='jieqi'，标题用节气提醒）。 */
char *engine_due_reminders_json(Engine *e) {
    if (!e) return strdup("[]");
    duk_context *ctx = e->ctx;
    if (duk_peval_string(ctx,
        "(function(){\n"
        "  var now = new Date();\n"
        "  var list = (typeof Festivals.upcoming === 'function')\n"
        "    ? Festivals.upcoming(now, 40) : [];\n"
        "  var out = [];\n"
        "  list.forEach(function(h){\n"
        "    if (h.daysLeft !== 0) return;\n"
        "    var r = h.rule;\n"
        "    if (r.calendar === 'jieqi' && !Festivals.jieqiVisible(r.name)) return;\n"
        "    out.push({\n"
        "      id: r.id, name: r.name,\n"
        "      calendar: r.calendar || 'lunar',\n"
        "      remindTime: r.remindTime || '08:00',\n"
        "      remindMsg: r.remindMsg || '',\n"
        "      repeat: r.repeat ? 1 : 0,\n"
        "      repeatMin: r.repeatMin > 0 ? r.repeatMin : 30,\n"
        "      level: r.level || 'minor'\n"
        "    });\n"
        "  });\n"
        "  return JSON.stringify(out);\n"
        "})()") != 0) {
        fprintf(stderr, "[engine] due reminders 取数失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("[]");
    }
    return take_string(ctx);
}

/* 取指定公历日的完整详情（不含近期节日，保证点击即出）。 */
char *engine_day_json(Engine *e, const char *date_ymd) {
    if (!e) return strdup("{}");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx,
        "(function(ymd){\n"
        "  var p = ymd.split('-').map(Number);\n"
        "  var dt = new Date(p[0], p[1]-1, p[2]);\n"
        "  var info = Cal.info(dt);\n"
        "  var L = info.lunar, T = info.tibetan;\n"
        "  var WD = ['周日','周一','周二','周三','周四','周五','周六'];\n"
        "  var t = new Date();\n"
        "  var isToday = (dt.getFullYear()===t.getFullYear() && dt.getMonth()===t.getMonth() && dt.getDate()===t.getDate());\n"
        "  var fs = Festivals.festivalsOn(info);\n"
        "  var jqvis = L.jieQi && Festivals.jieqiVisible(L.jieQi);\n"
        "  return JSON.stringify({\n"
        "    key: info.key,\n"
        "    solar: dt.getFullYear()+'年'+(dt.getMonth()+1)+'月'+dt.getDate()+'日',\n"
        "    ymd: ymd,\n"
        "    weekday: WD[dt.getDay()],\n"
        "    isToday: isToday,\n"
        "    lunarYear: (L.yearGanZhi||'')+(L.zodiac||'')+'年',\n"
        "    lunarMonthDay: L.monthLabel + L.dayLabel,\n"
        "    ganZhi: (L.yearGanZhi||'')+'年 · '+(L.monthGanZhi||'')+'月 · '+(L.dayGanZhi||'')+'日',\n"
        "    jieQi: jqvis ? (L.jieQi || '') : '',\n"
        "    prevJieQi: L.prevJieQi ? (L.prevJieQi.name+'（'+(function(s){var q=s.split('-');return (+q[1])+'月'+(+q[2])+'日';})(L.prevJieQi.date)+'）') : '',\n"
        "    nextJieQi: L.nextJieQi ? (L.nextJieQi.name+'（'+(function(s){var q=s.split('-');return (+q[1])+'月'+(+q[2])+'日';})(L.nextJieQi.date)+'）') : '',\n"
        "    tibetanYear: T ? ((T.rabByung||'')+'绕迥'+(T.yearName||'')) : '',\n"
        "    tibetanMonthDay: T ? ((T.monthTheme||'')+'月'+T.dayLabel) : '',\n"
        "    tibetanFlags: T ? [T.monthLeap?'闰月':'', T.dayLeap?'闰日':'', T.dayMiss?'缺日':''].filter(Boolean).join(' · ') : '',\n"
        "    yi: info.yi || [], ji: info.ji || [],\n"
        "    chong: info.chong || '', sha: info.sha || '', wuXing: info.wuXing || '',\n"
        "    festivals: fs.map(function(f){ return { name: f.name, calendar: f.calendar, level: f.level, custom: !!f.custom,\n"
        "      type: f.type || '', icon: f.icon || '', intro: f.intro || '', category: f.category || '', quiet: !!f.quiet }; })\n"
        "  });\n"
        "})") != 0) {
        fprintf(stderr, "[engine] day 取数失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("{}");
    }
    duk_push_string(ctx, date_ymd);
    if (duk_pcall(ctx, 1) != 0) {
        fprintf(stderr, "[engine] day 调用失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("{}");
    }
    return take_string(ctx);
}

/* 指定日期的三历月日数字（循环待办用）。见 engine.h。 */
char *engine_cal_json(Engine *e, const char *date_ymd) {
    if (!e) return strdup("{}");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx,
        "(function(ymd){\n"
        "  var dt;\n"
        "  if (ymd) { var p = ymd.split('-').map(Number);\n"
        "    dt = new Date(p[0], p[1]-1, p[2]); }\n"
        "  else dt = new Date();\n"
        "  var info = Cal.info(dt), L = info.lunar, T = info.tibetan;\n"
        "  return JSON.stringify({\n"
        "    solarMonth: dt.getMonth()+1, solarDay: dt.getDate(),\n"
        "    lunarMonth: L ? Math.abs(L.month) : 0, lunarDay: L ? L.day : 0,\n"
        "    tibetanMonth: T ? T.month : 0, tibetanDay: T ? T.day : 0\n"
        "  });\n"
        "})") != 0) {
        duk_pop(ctx);
        return strdup("{}");
    }
    if (date_ymd && date_ymd[0]) duk_push_string(ctx, date_ymd);
    else duk_push_null(ctx);
    if (duk_pcall(ctx, 1) != 0) {
        duk_pop(ctx);
        return strdup("{}");
    }
    return take_string(ctx);
}

/* 从 date_ymd 起 ahead 天内的节日（按 days 升序）。
 * 与 day_json 分开是因为它要逐日扫，跨度大时很贵。
 * 节气单独一行显示，这里排除；同一天重复节日只列一次。 */
char *engine_upcoming_json(Engine *e, const char *date_ymd, int ahead) {
    if (!e) return strdup("[]");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx,
        "(function(ymd, ahead){\n"
        "  var p = ymd.split('-').map(Number);\n"
        "  var base = new Date(p[0], p[1]-1, p[2]);\n"
        "  var out = [];\n"
        "  for (var i = 0; i <= ahead; i++) {\n"
        "    var d = new Date(base.getFullYear(), base.getMonth(), base.getDate() + i);\n"
        "    var info = Cal.info(d);\n"
        "    __festMap(info, 'show').forEach(function(f){\n"
        "      if (f.quiet) return;\n"
        "      out.push({ name: f.name, short: f.short, calendar: f.calendar,\n"
        "                 level: f.level, custom: !!f.custom, type: f.type || '',\n"
        "                 icon: f.icon || '', category: f.category || '',\n"
        "                 days: i, date: (d.getMonth()+1) + '/' + d.getDate() });\n"
        "    });\n"
        "  }\n"
        "  out.sort(function(a, b){ return a.days - b.days; });\n"
        "  return JSON.stringify(out);\n"
        "})") != 0) {
        fprintf(stderr, "[engine] upcoming 取数失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("[]");
    }
    duk_push_string(ctx, date_ymd);
    duk_push_int(ctx, ahead);
    if (duk_pcall(ctx, 2) != 0) {
        fprintf(stderr, "[engine] upcoming 调用失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("[]");
    }
    return take_string(ctx);
}

/* 内置节日列表（含启用状态、提醒配置、分组、文字说明、规则匹配所需字段）。
 * 提醒配置：已单独配置过的取覆盖值，否则取规则自带 remindDays 与默认值；
 * customRemind 标记是否被用户改过（界面可显示「已自定义」并允许恢复默认）。 */
char *engine_builtin_json(Engine *e) {
    if (!e) return strdup("[]");
    duk_context *ctx = e->ctx;
    if (duk_peval_string(ctx,
        "(function(){\n"
        "  var dis = Festivals.disabledList();\n"
        "  var out = Festivals.builtin.map(function(r){\n"
        "    var ov = Festivals.builtinRemind(r.id);\n"
        "    var eff = ov ? Object.assign({}, r, ov) : r;\n"
        "    var d = Festivals.describe(r);\n"
        "    var o = {\n"
        "      id: r.id, name: r.name, short: r.short || r.name,\n"
        "      calendar: r.calendar, month: r.month || 0, day: r.day || 0,\n"
        "      level: r.level || 'minor',\n"
        "      category: r.category || r.calendar || 'lunar',\n"
        "      when: d.when || '', schedule: d.schedule || '',\n"
        "      intro: r.intro || '',\n"
        "      everyMonth: !!(r.everyMonth || r.month === 0),\n"
        "      lastDayFallback: !!r.lastDayFallback,\n"
        "      leap: (r.leap === true ? true : (r.leap === false ? false : null)),\n"
        "      disabled: dis.indexOf(r.id) >= 0,\n"
        "      customRemind: !!ov,\n"
        "      remindDays: eff.remindDays || [0],\n"
        "      remindTime: eff.remindTime || '08:00',\n"
        "      remindMsg: eff.remindMsg || '',\n"
        "      repeat: !!eff.repeat,\n"
        "      repeatMin: eff.repeatMin > 0 ? eff.repeatMin : 30\n"
        "    };\n"
        "    if (r.days) o.days = r.days;\n"
        "    if (r.daysSmall) o.daysSmall = r.daysSmall;\n"
        "    if (r.months) o.months = r.months;\n"
        "    if (r.byMonth) o.byMonth = r.byMonth;\n"
        "    if (r.allDays) o.allDays = true;\n"
        "    if (r.introByMonth) o.introByMonth = r.introByMonth;\n"
        "    if (r.nthWeekday) o.nthWeekday = r.nthWeekday;\n"
        "    if (r.weekday !== undefined && r.weekday !== null) o.weekday = r.weekday;\n"
        "    return o;\n"
        "  });\n"
        "  return JSON.stringify(out);\n"
        "})()") != 0) {
        fprintf(stderr, "[engine] builtin 取数失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("[]");
    }
    return take_string(ctx);
}

/* 按内置节日 id + 临时提醒 patch 预览未来几次日期。
 * 规则差异（按月多日/整月/小月回退/节气）全部交给 Festivals.preview，
 * 弹窗改提醒天数时无需重新实现这些匹配逻辑。 */
char *engine_builtin_preview_json(Engine *e, const char *id,
                                  const char *patch_json, const char *from_ymd) {
    if (!e || !id) return strdup("{\"dates\":[]}");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx,
        "(function(id, patchRaw, fromYmd){\n"
        "  var patch = null;\n"
        "  if (patchRaw) { try { patch = JSON.parse(patchRaw); } catch (err) { patch = null; } }\n"
        "  var eff = Festivals.builtinEffective(id, patch);\n"
        "  if (!eff) return JSON.stringify({ dates: [] });\n"
        "  return JSON.stringify(Festivals.preview(eff, fromYmd || ''));\n"
        "})") != 0) {
        fprintf(stderr, "[engine] builtin preview 取数失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("{\"dates\":[]}");
    }
    duk_push_string(ctx, id);
    if (patch_json && patch_json[0]) duk_push_string(ctx, patch_json);
    else duk_push_string(ctx, "");
    if (from_ymd && from_ymd[0]) duk_push_string(ctx, from_ymd);
    else duk_push_string(ctx, "");
    if (duk_pcall(ctx, 3) != 0) {
        fprintf(stderr, "[engine] builtin preview 失败: %s\n", duk_safe_to_string(ctx, -1));
        duk_pop(ctx);
        return strdup("{\"dates\":[]}");
    }
    return take_string(ctx);
}

/* 导出配置 */
char *engine_export_json(Engine *e) {
    if (!e) return strdup("{}");
    duk_context *ctx = e->ctx;
    /* app 字段写新名字 luntib。导入时新旧都认（见 engine_import_json），
     * 这样改名前导出的配置文件仍然能导进来。 */
    if (duk_peval_string(ctx,
        "JSON.stringify({"
        "  app: 'luntib',"
        "  version: 1,"
        "  exportedAt: new Date().toISOString(),"
        "  custom: Festivals.getCustom(),"
        "  disabledBuiltin: Festivals.disabledList(),"
        "  builtinRemind: Festivals.builtinRemindMap()"
        "}, null, 2)") != 0) {
        duk_pop(ctx);
        return NULL;
    }
    return take_string(ctx);
}

/* 预热某月：算该月及前后各一周，填充 Cal.info 缓存 */
void engine_warm_month(Engine *e, int year, int month) {
    if (!e) return;
    duk_context *ctx = e->ctx;
    extern const char *WARMUP_JS;
    if (push_fn(ctx, WARMUP_JS) != 0) { duk_pop(ctx); return; }
    duk_push_int(ctx, year);
    duk_push_int(ctx, month);
    if (duk_pcall(ctx, 2) != 0) duk_pop(ctx); else duk_pop(ctx);
}

/* 分片预热：从 y/m/d 起算 span 天，只填缓存。
 * 供主界面用 g_idle_add 每次跑几天的形式慢慢把缓存热起来。 */
int engine_warm_slice(Engine *e, int year, int month, int day, int span) {
    if (!e) return 0;
    duk_context *ctx = e->ctx;
    if (push_fn(ctx,
        "(function(y, m, d, span){\n"
        "  var base = new Date(y, m - 1, d);\n"
        "  for (var i = 0; i < span; i++) {\n"
        "    Cal.info(new Date(base.getFullYear(), base.getMonth(), base.getDate() + i));\n"
        "  }\n"
        "})") != 0) { duk_pop(ctx); return 0; }
    duk_push_int(ctx, year);
    duk_push_int(ctx, month);
    duk_push_int(ctx, day);
    duk_push_int(ctx, span);
    int ok = 1;
    if (duk_pcall(ctx, 4) != 0) { ok = 0; }
    duk_pop(ctx);
    return ok ? span : 0;
}

char *engine_import_json(Engine *e, const char *json_text) {
    if (!e) return strdup("引擎未初始化");
    duk_context *ctx = e->ctx;
    if (push_fn(ctx,
        "(function(raw){\n"
        "  var data = JSON.parse(raw);\n"
        "  // 认两个名字：luntib 是改名后的，lunar-tibetan-tray 是旧版导出的。\n"
        "  // 旧配置必须能导进来，否则用户升级前备份的节日就白导出了。\n"
        "  var okApp = ['luntib', 'lunar-tibetan-tray'];\n"
        "  if (data.app && okApp.indexOf(data.app) < 0)\n"
        "    throw new Error('不是本程序的配置文件');\n"
        "  var custom = data.custom || [];\n"
        "  if (!Array.isArray(custom)) throw new Error('custom 字段格式错误');\n"
        "  // 清空现有自定义节日\n"
        "  Festivals.getCustom().slice().forEach(function(c){ Festivals.removeRule(c.id); });\n"
        "  custom.forEach(function(r){\n"
        "    if (!r.name) return;\n"
        "    var rule = Object.assign({}, r);\n"
        "    delete rule.id;\n"
        "    rule.level = 'custom';\n"
        "    rule.enabled = rule.enabled !== false;\n"
        "    Festivals.addRule(rule);\n"
        "  });\n"
        "  // 同步内置开关\n"
        "  var want = data.disabledBuiltin || [];\n"
        "  Festivals.builtin.forEach(function(b){\n"
        "    Festivals.setDisabled(b.id, want.indexOf(b.id) >= 0);\n"
        "  });\n"
        "  // 同步内置节日提醒覆盖（旧版导出文件没有这个字段，跳过即可）\n"
        "  var ov = data.builtinRemind;\n"
        "  if (ov && typeof ov === 'object' && !Array.isArray(ov)) {\n"
        "    Festivals.builtin.forEach(function(b){\n"
        "      var o = ov[b.id];\n"
        "      if (o && typeof o === 'object') Festivals.setBuiltinRemind(b.id, o);\n"
        "      else Festivals.clearBuiltinRemind(b.id);\n"
        "    });\n"
        "  }\n"
        "})") != 0) return take_string(ctx);
    duk_push_string(ctx, json_text);
    if (duk_pcall(ctx, 1) != 0) { char *m = take_string(ctx); return m; }
    duk_pop(ctx);
    engine_save_store(e);
    return NULL;
}
