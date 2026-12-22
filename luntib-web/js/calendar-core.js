/*!
 * calendar-core.js —— 统一历法封装
 *   农历：lunar-javascript (MIT) —— 节气/干支/宜忌/闰月均由寿星天文历算法计算
 *   藏历：历书差值表（见 tibetan.js）
 */
(function (global) {
  'use strict';

  var Solar = global.Solar;

  var LUNAR_MONTH = ['正', '二', '三', '四', '五', '六', '七', '八', '九', '十', '冬', '腊'];

  function pad(n) { return n < 10 ? '0' + n : '' + n; }

  function ymd(d) {
    return d.getFullYear() + '-' + pad(d.getMonth() + 1) + '-' + pad(d.getDate());
  }

  function fromYmd(s) {
    var p = s.split('-').map(Number);
    return new Date(p[0], p[1] - 1, p[2]);
  }

  function sameDay(a, b) {
    return a.getFullYear() === b.getFullYear() && a.getMonth() === b.getMonth() && a.getDate() === b.getDate();
  }

  /** 取某公历日的全部历法信息 */
  function info(date) {
    var solar = Solar.fromYmd(date.getFullYear(), date.getMonth() + 1, date.getDate());
    var l = solar.getLunar();

    var lunarMonthNum = l.getMonth();           // 负数 = 闰月
    var lunarLeap = lunarMonthNum < 0;
    var lunarDay = l.getDay();
    /* 本月天数（29 小月 / 30 大月）：十斋日、六斋日等按大小月有不同日期列表 */
    var lunarMonthDays = 30;
    try {
      if (typeof LunarMonth !== 'undefined' && LunarMonth.fromYm)
        lunarMonthDays = LunarMonth.fromYm(l.getYear(), lunarMonthNum).getDayCount();
    } catch (e) { lunarMonthDays = 30; }
    var jieQi = l.getJieQi();
    var prevJq = l.getPrevJieQi(true);
    var nextJq = l.getNextJieQi(true);

    var tib = global.Tibetan.fromSolar(date);

    var festivals = [];
    l.getFestivals().forEach(function (f) { festivals.push({ name: f, level: 'major', source: 'builtin' }); });
    l.getOtherFestivals().forEach(function (f) { festivals.push({ name: f, level: 'minor', source: 'builtin' }); });

    return {
      date: date,
      key: ymd(date),
      weekday: date.getDay(),

      // 农历
      lunar: {
        year: l.getYear(),
        month: Math.abs(lunarMonthNum),
        leap: lunarLeap,
        day: lunarDay,
        monthDays: lunarMonthDays,
        monthLabel: (lunarLeap ? '闰' : '') + LUNAR_MONTH[Math.abs(lunarMonthNum) - 1] + '月',
        dayLabel: l.getDayInChinese(),
        yearGanZhi: l.getYearInGanZhi(),
        monthGanZhi: l.getMonthInGanZhi(),
        dayGanZhi: l.getDayInGanZhi(),
        zodiac: l.getYearShengXiao(),
        jieQi: jieQi,
        prevJieQi: { name: prevJq.getName(), date: ymd(prevJq.getSolar().getYear() === 0 ? date : new Date(prevJq.getSolar().getYear(), prevJq.getSolar().getMonth() - 1, prevJq.getSolar().getDay())) },
        nextJieQi: { name: nextJq.getName(), date: ymd(new Date(nextJq.getSolar().getYear(), nextJq.getSolar().getMonth() - 1, nextJq.getSolar().getDay())) },
        short: (lunarDay === 1 ? (lunarLeap ? '闰' : '') + LUNAR_MONTH[Math.abs(lunarMonthNum) - 1] + '月' : l.getDayInChinese())
      },

      // 藏历
      tibetan: tib,

      // 黄历
      yi: l.getDayYi(),
      ji: l.getDayJi(),
      chong: l.getDayChongDesc(),
      sha: l.getDaySha(),
      wuXing: l.getDayNaYin(),

      festivals: festivals
    };
  }

  global.Cal = {
    info: info,
    ymd: ymd,
    fromYmd: fromYmd,
    sameDay: sameDay,
    pad: pad
  };
})(typeof window !== 'undefined' ? window : globalThis);