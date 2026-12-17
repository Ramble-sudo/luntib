/*!
 * festivals.js —— 节日与提醒引擎
 *
 * 规则对象结构：
 *   { id, calendar: 'lunar'|'tibetan', month, day, leap?, name, remindDays: [n...], enabled, custom }
 *
 * 农历 month 用正数表示月份序号；tibetan 用 1–12 月份序号。
 * 匹配时若规则 leap 为未指定，则闰月与正月都命中；leap:true 只匹配闰月。
 */
(function (global) {
  'use strict';

  var STORE_KEY = 'ltc.festivals.v1';

  /* ---------- 内置节日 ---------- */
  var BUILTIN = [
    // 农历大节
    { id: 'l-spring', calendar: 'lunar', month: 1, day: 1, name: '春节', remindDays: [7, 3, 1, 0], level: 'major' },
    { id: 'l-lantern', calendar: 'lunar', month: 1, day: 15, name: '元宵节', remindDays: [3, 1, 0], level: 'major' },
    { id: 'l-dragon', calendar: 'lunar', month: 2, day: 2, name: '龙抬头', remindDays: [1, 0], level: 'minor' },
    { id: 'l-duanwu', calendar: 'lunar', month: 5, day: 5, name: '端午节', remindDays: [7, 3, 1, 0], level: 'major' },
    { id: 'l-qixi', calendar: 'lunar', month: 7, day: 7, name: '七夕', remindDays: [1, 0], level: 'minor' },
    { id: 'l-zhongyuan', calendar: 'lunar', month: 7, day: 15, name: '中元节', remindDays: [1, 0], level: 'minor' },
    { id: 'l-midautumn', calendar: 'lunar', month: 8, day: 15, name: '中秋节', remindDays: [7, 3, 1, 0], level: 'major' },
    { id: 'l-chongyang', calendar: 'lunar', month: 9, day: 9, name: '重阳节', remindDays: [3, 1, 0], level: 'major' },
    { id: 'l-laba', calendar: 'lunar', month: 12, day: 8, name: '腊八节', remindDays: [3, 1, 0], level: 'minor' },
    { id: 'l-xiaonian', calendar: 'lunar', month: 12, day: 23, name: '小年', remindDays: [3, 1, 0], level: 'minor' },
    { id: 'l-chuxi', calendar: 'lunar', month: 12, day: 30, name: '除夕', remindDays: [7, 3, 1, 0], level: 'major', lastDayFallback: true },

    // 藏历大节
    { id: 't-losar', calendar: 'tibetan', month: 1, day: 1, short: '藏历新年', name: '藏历新年（洛萨）', remindDays: [15, 7, 3, 1, 0], level: 'major' },
    { id: 't-monlam', calendar: 'tibetan', month: 1, day: 15, short: '神变节', name: '神变节（默朗钦莫）', remindDays: [7, 3, 1, 0], level: 'major' },
    { id: 't-saga', calendar: 'tibetan', month: 4, day: 15, name: '萨嘎达瓦节', remindDays: [15, 7, 3, 1, 0], level: 'major' },
    { id: 't-chokhor', calendar: 'tibetan', month: 6, day: 4, name: '转法轮节', remindDays: [7, 1, 0], level: 'major' },
    { id: 't-lhabab', calendar: 'tibetan', month: 9, day: 22, short: '天降节', name: '天降节（拉巴堆钦）', remindDays: [7, 3, 1, 0], level: 'major' },
    { id: 't-gan-den', calendar: 'tibetan', month: 10, day: 25, short: '燃灯节', name: '燃灯节（甘丹阿曲）', remindDays: [7, 3, 1, 0], level: 'major' },
    { id: 't-tsok-8', calendar: 'tibetan', month: 0, day: 8, name: '药师佛节日', remindDays: [0], level: 'minor', everyMonth: true },
    { id: 't-tsok-10', calendar: 'tibetan', month: 0, day: 10, name: '莲师荟供日', remindDays: [0], level: 'minor', everyMonth: true },
    { id: 't-tsok-15', calendar: 'tibetan', month: 0, day: 15, name: '阿弥陀佛节日', remindDays: [0], level: 'minor', everyMonth: true },
    { id: 't-tsok-25', calendar: 'tibetan', month: 0, day: 25, name: '空行母荟供日', remindDays: [0], level: 'minor', everyMonth: true },
    { id: 't-tsok-30', calendar: 'tibetan', month: 0, day: 30, name: '释迦牟尼佛节日', remindDays: [0], level: 'minor', everyMonth: true }
  ];

  /* ---------- 存取 ---------- */
  function loadCustom() {
    try {
      var raw = global.localStorage.getItem(STORE_KEY);
      return raw ? JSON.parse(raw) : [];
    } catch (e) { return []; }
  }

  function saveCustom(list) {
    global.localStorage.setItem(STORE_KEY, JSON.stringify(list));
  }

  var customCache = loadCustom();

  /* ---------- 内置节日的启停 ---------- */
  var DISABLED_KEY = 'ltc.disabledBuiltin.v1';
  var disabledCache = (function () {
    try {
      var raw = global.localStorage.getItem(DISABLED_KEY);
      return raw ? JSON.parse(raw) : [];
    } catch (e) { return []; }
  })();

  function disabledList() { return disabledCache.slice(); }

  function isDisabled(id) { return disabledCache.indexOf(id) >= 0; }

  function setDisabled(id, off) {
    var i = disabledCache.indexOf(id);
    if (off && i < 0) disabledCache.push(id);
    else if (!off && i >= 0) disabledCache.splice(i, 1);
    global.localStorage.setItem(DISABLED_KEY, JSON.stringify(disabledCache));
  }

  /* ---------- 内置节日的提醒覆盖 ----------
   * 内置规则本身不可改，但用户可以给任意内置节日单独配置提醒方式
   * （提前天数 / 时刻 / 自定义语句 / 重复间隔），存在这个 map 里。
   * 未配置过的内置节日沿用 BUILTIN 自带的 remindDays 与默认 08:00。 */
  var REMIND_KEY = 'ltc.builtinRemind.v1';
  var remindCache = (function () {
    try {
      var raw = global.localStorage.getItem(REMIND_KEY);
      var o = raw ? JSON.parse(raw) : {};
      return (o && typeof o === 'object' && !Array.isArray(o)) ? o : {};
    } catch (e) { return {}; }
  })();

  function builtinRemind(id) {
    var o = remindCache[id];
    return o ? Object.assign({}, o) : null;
  }

  function builtinRemindMap() {
    var out = {};
    Object.keys(remindCache).forEach(function (k) {
      out[k] = Object.assign({}, remindCache[k]);
    });
    return out;
  }

  function setBuiltinRemind(id, patch) {
    var cur = remindCache[id] || {};
    if (!patch) {
      delete remindCache[id];
    } else {
      cur = Object.assign({}, cur, patch);
      // remindDays 必须是数字数组；空数组视为未配置（回退到内置默认）
      if (cur.remindDays && cur.remindDays.length === 0) delete cur.remindDays;
      remindCache[id] = cur;
    }
    global.localStorage.setItem(REMIND_KEY, JSON.stringify(remindCache));
  }

  function clearBuiltinRemind(id) {
    delete remindCache[id];
    global.localStorage.setItem(REMIND_KEY, JSON.stringify(remindCache));
  }

  /* 把提醒覆盖合并到规则上（不改原对象）：内置节日用覆盖值，
   * 自定义节日原样返回。这样 upcoming/activeRules 拿到的规则已带最终配置。 */
  function withRemind(r) {
    if (r.custom) return r;
    var o = remindCache[r.id];
    if (!o) return r;
    var m = Object.assign({}, r, o);
    m.custom = false;
    return m;
  }

  function activeRules() {
    return allRules().filter(function (r) {
      return r.enabled !== false && !isDisabled(r.id);
    }).map(withRemind);
  }

  function allRules() {
    return BUILTIN.concat(customCache.map(function (c) {
      return Object.assign({ custom: true, enabled: c.enabled !== false }, c);
    }));
  }

  function addRule(rule) {
    rule.id = rule.id || 'c-' + Date.now().toString(36) + Math.random().toString(36).slice(2, 6);
    customCache.push(rule);
    saveCustom(customCache);
    return rule;
  }

  function updateRule(id, patch) {
    var i = customCache.findIndex(function (c) { return c.id === id; });
    if (i < 0) return false;
    customCache[i] = Object.assign(customCache[i], patch);
    saveCustom(customCache);
    return true;
  }

  function removeRule(id) {
    customCache = customCache.filter(function (c) { return c.id !== id; });
    saveCustom(customCache);
  }

  function getCustom() { return customCache.slice(); }

  /** 判断某条规则是否命中这一天的历法数据 */
  function matches(rule, day) {
    if (rule.calendar === 'lunar') {
      var L = day.lunar;
      if (!L) return false;
      if (rule.month > 0 && L.month !== rule.month) return false;
      if (rule.leap === true && !L.leap) return false;
      if (rule.day === 30 && L.day === 29 && rule.lastDayFallback) return true; // 除夕落在廿九
      return L.day === rule.day;
    }
    if (rule.calendar === 'tibetan') {
      var T = day.tibetan;
      if (!T) return false;
      if (rule.everyMonth || rule.month === 0) {
        return T.day === rule.day;
      }
      if (T.month !== rule.month) return false;
      if (rule.leap === true && !T.monthLeap) return false;
      if (rule.leap === false && T.monthLeap) return false;
      if (rule.day === 30 && T.day === 29 && rule.lastDayFallback) return true;
      return T.day === rule.day;
    }
    return false;
  }

  /** 收集某天命中的全部节日 */
  function festivalsOn(day) {
    var out = [];
    activeRules().forEach(function (r) {
      if (matches(r, day)) {
        out.push({
          id: r.id, name: r.name, short: r.short || r.name,
          calendar: r.calendar, level: r.level || 'custom', custom: !!r.custom
        });
      }
    });
    return out;
  }

  /**
   * 计算从 from 起 lookahead 天内的提醒
   * 返回 [{ rule, targetDate, daysLeft, onDate }]
   */
  function upcoming(from, lookahead) {
    var list = [];
    var rules = activeRules();
    // 规则若有 0 天提醒，视为当天提醒
    var maxRemind = 0;
    rules.forEach(function (r) {
      (r.remindDays || [0]).forEach(function (n) { if (n > maxRemind) maxRemind = n; });
    });
    var horizon = Math.min(Math.max(lookahead, maxRemind + 1), 400);

    // 逐日扫描，记录规则命中日
    var hits = {};
    for (var i = 0; i <= horizon; i++) {
      var d = new Date(from.getFullYear(), from.getMonth(), from.getDate() + i);
      var day = global.Cal.info(d);
      rules.forEach(function (r) {
        if (!matches(r, day)) return;
        var k = r.id;
        if (!hits[k] || hits[k].date > d) hits[k] = { rule: r, date: d, info: day };
      });
    }

    Object.keys(hits).forEach(function (k) {
      var h = hits[k];
      var daysLeft = Math.round((h.date - new Date(from.getFullYear(), from.getMonth(), from.getDate())) / 86400000);
      var reminds = h.rule.remindDays || [0];
      var hit = reminds.some(function (n) { return n === daysLeft; });
      if (hit) {
        list.push({ rule: h.rule, targetDate: h.date, daysLeft: daysLeft, info: h.info });
      }
    });

    list.sort(function (a, b) { return a.daysLeft - b.daysLeft; });
    return list;
  }

  /**
   * 列出未来若干天内命中的节日（不做提醒天数过滤，仅按日期排序）
   */
  function nextList(from, lookahead) {
    var rules = activeRules();
    var out = [];
    var base = new Date(from.getFullYear(), from.getMonth(), from.getDate());
    for (var i = 0; i <= lookahead; i++) {
      var d = new Date(base.getFullYear(), base.getMonth(), base.getDate() + i);
      var day = global.Cal.info(d);
      rules.forEach(function (r) {
        if (matches(r, day)) {
          out.push({ rule: r, targetDate: d, daysLeft: i, info: day });
        }
      });
    }
    out.sort(function (a, b) { return a.daysLeft - b.daysLeft; });
    return out;
  }

  global.Festivals = {
    builtin: BUILTIN,
    allRules: allRules,
    activeRules: activeRules,
    festivalsOn: festivalsOn,
    upcoming: upcoming,
    nextList: nextList,
    addRule: addRule,
    updateRule: updateRule,
    removeRule: removeRule,
    getCustom: getCustom,
    matches: matches,
    disabledList: disabledList,
    isDisabled: isDisabled,
    setDisabled: setDisabled,
    builtinRemind: builtinRemind,
    builtinRemindMap: builtinRemindMap,
    setBuiltinRemind: setBuiltinRemind,
    clearBuiltinRemind: clearBuiltinRemind
  };
})(typeof window !== 'undefined' ? window : globalThis);