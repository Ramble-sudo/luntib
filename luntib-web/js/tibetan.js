/*!
 * tibetan.js —— 藏历换算引擎
 *
 * 数据源自《藏历、公历、农历对照百年历书（1951–2050）》，
 * 经 stonelf/zangli（MIT）整理为逐月「特殊日」差值表。
 * 覆盖范围：1951-01-08 ~ 2051-02-11。
 *
 * 表结构：specialDays[年][月] = [d, ...]
 *   每月名义 30 天，表内记录该月的增减：
 *     d < 0  → 第 (-d) 日缺日（跳过）
 *     d > 0  → 第 d 日之后多一个闰日
 *     d == 0 → 本月为闰月
 */
(function (global) {
  'use strict';

  var RAW = global.TIBETAN_RAW;
  var specialDays = RAW.specialDays;
  var startDate = new Date(RAW.startDate);
  var endDate = new Date(RAW.endDate);

  var ELEMENTS = ['铁', '铁', '水', '水', '木', '木', '火', '火', '土', '土'];
  var ZODIAC = ['虎', '兔', '龙', '蛇', '马', '羊', '猴', '鸡', '狗', '猪', '鼠', '牛'];
  var MONTH_NUM = ['正', '二', '三', '四', '五', '六', '七', '八', '九', '十', '十一', '十二'];
  var MONTH_NAME = ['神变', '苦行', '具香', '萨嘎', '作净', '明净', '具醉', '具贤', '天降', '持众', '庄严', '满意'];
  var DAY_NAMES = ['初一', '初二', '初三', '初四', '初五', '初六', '初七', '初八', '初九', '初十',
    '十一', '十二', '十三', '十四', '十五', '十六', '十七', '十八', '十九', '二十',
    '廿一', '廿二', '廿三', '廿四', '廿五', '廿六', '廿七', '廿八', '廿九', '三十'];

  function atMidnight(d) {
    return new Date(d.getFullYear(), d.getMonth(), d.getDate());
  }

  function inRange(d) {
    var t = atMidnight(d).getTime();
    return t >= startDate.getTime() && t <= endDate.getTime();
  }

  /** 公历 → 藏历。返回 null 表示超出历书范围。 */
  function fromSolar(date) {
    if (!inRange(date)) return null;
    var d = atMidnight(date);
    var days = Math.round((d - startDate) / 86400000);

    var countingDays = 0;
    for (var years = 0; years < specialDays.length; years++) {
      var leapMonths = 0;
      for (var months = 0; months < specialDays[years].length; months++) {
        var spec = specialDays[years][months];
        var tDays = 30;
        for (var i = 0; i < spec.length; i++) {
          if (spec[i] < 0) tDays--;
          else if (spec[i] > 0) tDays++;
          else leapMonths++;
        }

        if (countingDays + tDays <= days) {
          countingDays += tDays;
          continue;
        }

        // 命中本月，逐条还原日序
        var dayLeap = false, dayMiss = false, monthLeap = false;
        var dayIdx = days - countingDays;
        for (var j = 0; j < spec.length; j++) {
          var sd = spec[j];
          if (sd === 0) {
            monthLeap = true;
            continue;
          }
          if (sd + 1 === -dayIdx) { dayMiss = true; dayIdx++; }
          else if (sd === dayIdx) { dayLeap = true; dayIdx--; }
          else if (sd > 0 && sd < dayIdx) dayIdx--;
          else if (sd < 0 && -sd - 1 < dayIdx) dayIdx++;
        }

        var realMonth = months;
        if (years === 0) realMonth = 12 - specialDays[0].length;

        // 月份序号统一为 1-based（闰月与同名常月同号，用 monthLeap 区分）
        var monthNo = realMonth - leapMonths + 1;

        var element = ELEMENTS[years % 10];
        var zodiac = ZODIAC[years % 12];
        // 绕迥：第 1 绕迥始于 1027 年；表首年（years=0）为藏历 1950 年
        var tibYearNo = 1950 + years;
        var rabByung = Math.floor((tibYearNo - 1027) / 60) + 1;
        var yearInCycle = ((tibYearNo - 1027) % 60) + 1;

        var monthLabel = (monthLeap ? '闰' : '') + MONTH_NUM[realMonth - leapMonths];
        var monthTheme = (monthLeap ? '闰' : '') + MONTH_NAME[realMonth - leapMonths];
        var dayName = (dayLeap ? '闰' : '') + DAY_NAMES[dayIdx];

        return {
          year: years,
          tibYearNo: tibYearNo,
          element: element,
          zodiac: zodiac,
          gender: years % 2 === 0 ? '阳' : '阴',
          yearName: element + zodiac + '年',
          rabByung: rabByung,
          yearInCycle: yearInCycle,
          month: monthNo,
          monthLabel: monthLabel,
          monthTheme: monthTheme,
          monthLeap: monthLeap,
          day: dayIdx + 1,
          dayLabel: dayName,
          dayLeap: dayLeap,
          dayMiss: dayMiss,
          text: element + zodiac + '年' + monthLabel + '月(' + monthTheme + '月)' + dayName
        };
      }
    }
    return null;
  }

  /**
   * 藏历 → 公历。遍历该藏历年逐日正向换算，保证与 fromSolar 完全互逆。
   * @param {number} tibYear   年份索引（fromSolar 返回的 year 字段）
   * @param {number} monthNum  月号 1-12（闰月与同名常月同号）
   * @param {number} dayNum    日号 1-30
   * @param {boolean} [wantLeapMonth] 指定闰月(true)或常月(false)；省略则不区分
   * @param {boolean} [wantLeapDay]   指定闰日(true)或常日(false)；省略则不区分
   */
  function toSolar(tibYear, monthNum, dayNum, wantLeapMonth, wantLeapDay) {
    if (tibYear < 0 || tibYear >= specialDays.length) return null;
    var base = atMidnight(startDate);
    var offset = 0;
    for (var y = 0; y < tibYear; y++) {
      for (var m = 0; m < specialDays[y].length; m++) {
        offset += physicalDays(specialDays[y][m]);
      }
    }
    var span = 0;
    for (var m2 = 0; m2 < specialDays[tibYear].length; m2++) {
      span += physicalDays(specialDays[tibYear][m2]);
    }
    for (var i = 0; i < span; i++) {
      var d = new Date(base.getTime() + (offset + i) * 86400000);
      var t = fromSolar(d);
      if (!t || t.month !== monthNum || t.day !== dayNum) continue;
      if (wantLeapMonth !== undefined && !!t.monthLeap !== !!wantLeapMonth) continue;
      if (wantLeapDay !== undefined && !!t.dayLeap !== !!wantLeapDay) continue;
      return d;
    }
    return null;
  }

  /** 某月的实际天数（名义 30 天，加减缺日与闰日） */
  function physicalDays(spec) {
    var n = 30;
    for (var i = 0; i < spec.length; i++) {
      if (spec[i] < 0) n--;
      else if (spec[i] > 0) n++;
    }
    return n;
  }

  /**
   * 快速查找某藏历年里所有匹配「月号 + 日号」的公历日期。
   * 不走逐日 fromSolar 全表扫描：直接按 specialDays 表定位月份的物理起点，
   * 只在本月内逐日还原日序，用于节日预览/提醒等需要频繁换算的场景。
   * @param {number} tibYear 年份索引（与 fromSolar 的 year 字段一致）
   * @param {number} monthNum 月号 1-12
   * @param {number} dayNum 日号 1-30
   * @param {boolean} [wantLeapMonth] 指定闰月(true)或常月(false)；省略则不区分
   * @returns {Date[]} 命中的公历日期（升序，通常 0-2 个）
   */
  function matchesInYear(tibYear, monthNum, dayNum, wantLeapMonth) {
    var out = [];
    if (tibYear < 0 || tibYear >= specialDays.length) return out;
    if (!(monthNum >= 1 && monthNum <= 12) || !(dayNum >= 1 && dayNum <= 30)) return out;
    var base = atMidnight(startDate);
    var offset = 0;
    for (var y = 0; y < tibYear; y++) {
      for (var m = 0; m < specialDays[y].length; m++)
        offset += physicalDays(specialDays[y][m]);
    }
    var months = specialDays[tibYear];
    var leapBefore = 0;
    for (var mi = 0; mi < months.length; mi++) {
      var spec = months[mi];
      var tDays = physicalDays(spec);
      var monthLeap = false;
      for (var z = 0; z < spec.length; z++) if (spec[z] === 0) monthLeap = true;
      var realMonth = (tibYear === 0) ? (12 - specialDays[0].length) : mi;
      var monthNo = realMonth - leapBefore + 1;
      if (monthNo === monthNum &&
          (wantLeapMonth === undefined || !!wantLeapMonth === monthLeap)) {
        /* 逐日还原本月日序（与 fromSolar 的 dayIdx/dayLeap 算法一致） */
        for (var dayIdx0 = 0; dayIdx0 < tDays; dayIdx0++) {
          var dayIdx = dayIdx0;
          var dayLeap = false;
          for (var j = 0; j < spec.length; j++) {
            var sd = spec[j];
            if (sd === 0) continue;
            if (sd + 1 === -dayIdx) dayIdx++;
            else if (sd === dayIdx) { dayLeap = true; dayIdx--; }
            else if (sd > 0 && sd < dayIdx) dayIdx--;
            else if (sd < 0 && -sd - 1 < dayIdx) dayIdx++;
          }
          if (dayIdx + 1 === dayNum) {
            out.push(new Date(base.getTime() + (offset + dayIdx0) * 86400000));
          }
        }
      }
      if (monthLeap) leapBefore++;
      offset += tDays;
    }
    return out;
  }

  /** 某公历日的殊胜日/节日信息（内置基础版，可被用户自定义覆盖） */
  function builtinFestival(t, date) {
    var out = [];
    if (!t || t.dayLeap) return out;
    var m = t.month, d = t.day;
    if (m === 1 && d === 1) out.push({ name: '藏历新年（洛萨）', level: 'major' });
    if (m === 1 && d >= 1 && d <= 15) out.push({ name: '神变月', level: 'info' });
    if (m === 4 && d >= 1 && d <= 15) out.push({ name: '萨嘎月', level: 'info' });
    if (m === 1 && d === 15) out.push({ name: '神变节（默朗钦莫）', level: 'major' });
    if (m === 4 && d === 15) out.push({ name: '萨嘎达瓦节', level: 'major' });
    if (m === 6 && d === 4) out.push({ name: '转法轮节', level: 'major' });
    if (m === 9 && d === 22) out.push({ name: '天降节（拉巴堆钦）', level: 'major' });
    if (m === 10 && d === 25) out.push({ name: '燃灯节（甘丹阿曲）', level: 'major' });
    if (d === 8) out.push({ name: '药师佛节日', level: 'minor' });
    if (d === 10) out.push({ name: '莲师荟供日', level: 'minor' });
    if (d === 15) out.push({ name: '阿弥陀佛节日', level: 'minor' });
    if (d === 25) out.push({ name: '空行母荟供日', level: 'minor' });
    if (d === 30) out.push({ name: '释迦牟尼佛节日', level: 'minor' });
    return out;
  }

  global.Tibetan = {
    fromSolar: fromSolar,
    toSolar: toSolar,
    matchesInYear: matchesInYear,
    inRange: inRange,
    builtinFestival: builtinFestival,
    startDate: startDate,
    endDate: endDate,
    monthNames: MONTH_NAME,
    monthNums: MONTH_NUM,
    dayNames: DAY_NAMES
  };
})(typeof window !== 'undefined' ? window : globalThis);