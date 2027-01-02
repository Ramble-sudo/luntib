/*! app.js —— 界面交互 */
(function () {
  'use strict';

  var $ = function (s) { return document.querySelector(s); };
  var $$ = function (s) { return Array.prototype.slice.call(document.querySelectorAll(s)); };

  var today = new Date();
  today = new Date(today.getFullYear(), today.getMonth(), today.getDate());

  var state = {
    cursor: new Date(today.getFullYear(), today.getMonth(), 1),
    selected: today,
    showLunar: true,
    showTibetan: true,
    showFest: true,
    filters: { jq: true, lunar: true, tibetan: true, custom: true },
    editingId: null,
    bgMode: 'auto',   // 'auto' = 每日轮换；否则为某个主题 key
    bgPick: 0,        // 手动模式下，该主题图片池里的当前索引
    bgOn: true,       // 是否显示背景图片
    palette: 'warm'   // 整体配色：warm / green / cyan / lavender
  };

  var FILTER_NAME = { jq: '节气', lunar: '农历节日', tibetan: '藏历节日', custom: '自定义节日' };

  // 小工具：HTML 转义（节日名/说明可能含 & < >）
  function esc(s) {
    return String(s == null ? '' : s)
      .replace(/&/g, '&amp;').replace(/</g, '&lt;')
      .replace(/>/g, '&gt;').replace(/"/g, '&quot;');
  }

  // 图例开关：自定义节日按 custom；节气按 jq；汉传/藏传佛教节日按农历或藏历归类；
  // 静斋（level==='quiet'）与普通节日同属农历/藏历，由页面弱化显示。
  function typeOn(ruleOrFest) {
    if (!ruleOrFest) return true;
    if (ruleOrFest.custom) return state.filters.custom !== false;
    if (ruleOrFest.calendar === 'jieqi') return state.filters.jq !== false;
    var k = ruleOrFest.calendar === 'tibetan' ? 'tibetan' : 'lunar';
    return state.filters[k] !== false;
  }

  // 自定义类型标签/图标
  function festType(r) {
    if (!r) return 'birthday';
    if (r.type === 'memorial') return 'memorial';
    if (r.type === 'birthday') return 'birthday';
    if (r.custom) return 'birthday';
    return '';
  }
  function festIconHtml(r, size) {
    var t = festType(r);
    if (!t) return '';
    var src = 'assets/' + t + '.png';
    var alt = t === 'memorial' ? '纪念日' : '生日';
    return '<img class="ficon" src="' + src + '" alt="' + alt + '" width="' + (size || 14)
      + '" height="' + (size || 14) + '" title="' + alt + '">';
  }

  /* ---------------- 每日轮换背景 ---------------- */
  // 三组图案按日期轮换；每组图片放在 assets/daily/groupN/ 下，按 p-1.svg、p-2.svg… 命名
  var DAILY_THEMES = [
    { key: 'group1', name: '图案组一', dir: 'assets/daily/group1/' },
    { key: 'group2', name: '图案组二', dir: 'assets/daily/group2/' },
    { key: 'group3', name: '图案组三', dir: 'assets/daily/group3/' }
  ];
  var DAILY_EXTS = ['svg', 'png', 'jpg', 'jpeg', 'webp'];

  function dayOfYear(d) {
    var start = new Date(d.getFullYear(), 0, 1);
    return Math.round((d - start) / 86400000);
  }

  function imageExists(url, done) {
    var img = new Image();
    img.onload = function () { done(true); };
    img.onerror = function () { done(false); };
    img.src = url;
  }

  // 单个文件名依次尝试各种扩展名，找到第一个存在的
  function tryExt(stem, i, done) {
    if (i >= DAILY_EXTS.length) return done(null);
    var url = stem + '.' + DAILY_EXTS[i];
    imageExists(url, function (ok) {
      if (ok) return done(url);
      tryExt(stem, i + 1, done);
    });
  }

  // 构造某个图案组的图片池：优先 manifest.js 里列出的文件名，否则在该组目录按 p-1/p-2… 自动发现
  function buildThemePool(theme, done) {
    var dir = theme.dir || ('assets/daily/' + theme.key + '/');
    var configured = (window.DAILY_IMAGES || {})[theme.key];
    if (configured && configured.length) {
      var urls = configured.map(function (p) {
        return /^(https?:|\/|\.\.\/)/.test(p) ? p : dir + p;
      });
      var pool = [], i = 0;
      (function next() {
        if (i >= urls.length) return done(pool);
        imageExists(urls[i], function (ok) {
          if (ok) pool.push(urls[i]);
          i++;
          next();
        });
      })();
      return;
    }

    var found = [], n = 1, misses = 0;
    (function nextName() {
      if (n > 40 || misses >= 3) return done(found);
      var stem = dir + 'p-' + n;
      tryExt(stem, 0, function (url) {
        if (url) { found.push(url); misses = 0; } else { misses++; }
        n++;
        nextName();
      });
    })();
  }

  var VALID_PALETTES = ['warm', 'green', 'cyan', 'lavender'];

  // 手动选择的背景偏好存本地，刷新后保持
  function saveBgPref() {
    try {
      localStorage.setItem('ltc.bgmode.v1', state.bgMode);
      localStorage.setItem('ltc.bgpick.v1', String(state.bgPick));
      localStorage.setItem('ltc.bgon.v1', state.bgOn ? '1' : '0');
    } catch (e) { /* file:// 下个别浏览器禁用存储时忽略 */ }
  }
  function loadBgPref() {
    try {
      var m = localStorage.getItem('ltc.bgmode.v1');
      if (m && (m === 'auto' || DAILY_THEMES.some(function (t) { return t.key === m; }))) state.bgMode = m;
      var p = parseInt(localStorage.getItem('ltc.bgpick.v1'), 10);
      if (!isNaN(p) && p >= 0) state.bgPick = p;
      var on = localStorage.getItem('ltc.bgon.v1');
      if (on === '0' || on === '1') state.bgOn = on === '1';
    } catch (e) { /* 忽略 */ }
  }
  function savePalette() {
    try { localStorage.setItem('ltc.palette.v1', state.palette); } catch (e) { /* 忽略 */ }
  }
  function loadPalette() {
    try {
      var p = localStorage.getItem('ltc.palette.v1');
      if (p && VALID_PALETTES.indexOf(p) >= 0) state.palette = p;
    } catch (e) { /* 忽略 */ }
  }
  function applyPalette() {
    document.body.setAttribute('data-palette', state.palette);
    var sel = $('#paletteSel');
    if (sel) sel.value = state.palette;
  }

  function applyDailyBg() {
    var grid = $('#grid');
    var card = grid.closest('.calcard');
    // 开关关闭时不显示任何背景，格子恢复纯色，保证文字清晰
    if (!state.bgOn) {
      grid.style.backgroundImage = 'none';
      card.classList.remove('has-bg');
      grid.title = '背景已关闭';
      return;
    }
    var n = dayOfYear(today);
    var manual = state.bgMode !== 'auto';
    var theme = manual
      ? DAILY_THEMES.filter(function (t) { return t.key === state.bgMode; })[0]
      : DAILY_THEMES[n % DAILY_THEMES.length];
    if (!theme) theme = DAILY_THEMES[0];

    buildThemePool(theme, function (pool) {
      var countEl = $('#bgCount');
      if (manual && countEl) countEl.textContent = pool.length ? '第 ' + (state.bgPick % pool.length + 1) + '/' + pool.length + ' 张' : '0 张';
      if (!pool.length) {
        grid.style.backgroundImage = 'none';
        card.classList.remove('has-bg');
        grid.title = theme.name + '：暂无图片（把图片放进 assets/daily/ 即可）';
        return;
      }
      var pick = manual ? state.bgPick % pool.length : Math.floor(n / DAILY_THEMES.length) % pool.length;
      grid.style.backgroundImage = 'url("' + pool[pick] + '")';
      card.classList.add('has-bg');
      grid.title = manual
        ? '背景：' + theme.name + ' · 第 ' + (pick + 1) + '/' + pool.length + ' 张（手动选择）'
        : '今日背景：' + theme.name + ' · 第 ' + (pick + 1) + '/' + pool.length + ' 张（同一主题每次轮到时换下一张）';
    });
  }

  /* ---------------- 通用 ---------------- */
  function toast(msg) {
    var t = $('#toast');
    t.textContent = msg;
    t.classList.add('on');
    clearTimeout(t._tid);
    t._tid = setTimeout(function () { t.classList.remove('on'); }, 1900);
  }

  var WD = ['周日', '周一', '周二', '周三', '周四', '周五', '周六'];

  /* ---------------- 顶栏今日 ---------------- */
  // 月范围文案：首末月份相同时只显示一个
  function rangeLabel(a, b) {
    if (!a && !b) return '';
    if (!b || a === b) return a || b;
    return a + ' — ' + b;
  }

  function renderToday() {
    var d = Cal.info(today);
    var L = d.lunar, T = d.tibetan;
    // 今天所在自然月的首末，用来取本月的农历/藏历月范围
    var mFirst = new Date(today.getFullYear(), today.getMonth(), 1);
    var mLast = new Date(today.getFullYear(), today.getMonth() + 1, 0);
    var fInfo = Cal.info(mFirst), lInfo = Cal.info(mLast);

    var html = '<div class="big">' + d.date.getFullYear() + '年' + (d.date.getMonth() + 1) + '月' + d.date.getDate() + '日'
      + '<span style="font-size:13px;color:var(--ink-2);font-weight:400;margin-left:8px">' + WD[d.weekday] + '</span></div>';

    // 第 2 行：农历年（丙午马年）在最前，其次本月月范围、今日农历、节气
    var lunarRange = rangeLabel(fInfo.lunar.monthLabel, lInfo.lunar.monthLabel);
    html += '<div class="lines"><span style="color:var(--ink-3)">农历</span>'
      + (L.yearGanZhi ? L.yearGanZhi + L.zodiac + '年 · ' : '')
      + (lunarRange ? lunarRange + ' · ' : '')
      + '今日农历 <b>' + L.monthLabel + L.dayLabel + '</b>'
      + ((L.jieQi && Festivals.jieqiVisible(L.jieQi)) ? ' · ' + L.jieQi : '')
      + '</div>';

    // 第 3 行：藏历年（17绕迥火马年）在最前，其次本月月范围、今日藏历
    if (T) {
      var tibRange = fInfo.tibetan && lInfo.tibetan
        ? rangeLabel(fInfo.tibetan.monthLabel + '月', lInfo.tibetan.monthLabel + '月')
        : '';
      html += '<div class="lines"><span style="color:var(--ink-3)">藏历</span>'
        + (T.rabByung ? T.rabByung + '绕迥' + T.yearName + ' · ' : '')
        + (tibRange ? tibRange + ' · ' : '')
        + '今日藏历 <i>' + T.monthTheme + T.dayLabel + '</i>'
        + (T.dayLeap ? ' <span style="color:var(--ink-3)">（闰日）</span>' : '')
        + (T.dayMiss ? ' <span style="color:var(--ink-3)">（缺日）</span>' : '')
        + '</div>';
    }

    var fs = Festivals.festivalsOn(d).filter(typeOn);
    // 静斋（十斋日等）只在没有正节时显示，避免把正节挤掉
    var loud = fs.filter(function (f) { return !f.quiet; });
    var showFs = loud.length ? loud : fs.slice(0, 1);
    if (showFs.length) {
      html += '<div class="lines" style="margin-top:3px">' + showFs.map(function (f) {
        return '<span style="color:var(--gold)">' + esc(f.name) + '</span>';
      }).join(' · ') + '</div>';
    }
    $('#todayBox').innerHTML = html;
  }

  /* ---------------- 月视图 ---------------- */
  function renderGrid() {
    var y = state.cursor.getFullYear(), m = state.cursor.getMonth();
    var first = new Date(y, m, 1);
    var startPad = first.getDay();
    var start = new Date(y, m, 1 - startPad);

    $('#ymLabel').textContent = y + '年' + (m + 1) + '月';

    // 按本月实际占用周数渲染：整月装得进 5 行就不留第 6 行空白
    var daysInMonth = new Date(y, m + 1, 0).getDate();
    var rows = Math.max(5, Math.ceil((startPad + daysInMonth) / 7));
    var total = rows * 7;

    var html = '';
    for (var i = 0; i < total; i++) {
      var d = new Date(start.getFullYear(), start.getMonth(), start.getDate() + i);
      var info = Cal.info(d);
      var cls = ['cell'];
      if (d.getMonth() !== m) cls.push('out');
      if (Cal.sameDay(d, today)) cls.push('is-today');
      if (Cal.sameDay(d, state.selected)) cls.push('sel');

      var fs = state.showFest ? Festivals.festivalsOn(info).filter(typeOn) : [];

      var inner = '<div class="d">' + d.getDate() + '</div>';

      // 行末标记：菱形=节气，圆形=农历/藏历节日，方形=自定义；颜色各不相同
      function mark(kind, title) {
        return '<span class="mk ' + kind + '" title="' + title + '"></span>';
      }
      function festMark(f) {
        var shape = f.custom ? 'square' : 'circle';
        var color = f.custom ? 'custom' : f.calendar;
        if (f.calendar === 'jieqi') color = 'jq';
        else if (f.category === 'han' || f.category === 'hanfast') color = 'han';
        else if (f.category === 'tibspecial') color = 'tibspecial';
        else if (f.category === 'solar') color = 'solar';
        return mark(shape + ' ' + color, f.name);
      }
      function festText(f) {
        var icon = f.custom ? festIconHtml(f, 11) : '';
        return icon + esc(f.short || f.name);
      }
      // 文本与标记分栏，标记统一贴行末（右端）对齐，长文本省略号不挤走标记
      function row(cls, text, mk, title) {
        return '<div class="' + cls + '"' + (title ? ' title="' + title + '"' : '')
          + '><span class="tx">' + text + '</span>' + (mk || '') + '</div>';
      }

      // 农历行：节气优先（受图例与内置启停控制），其次农历节日，最后日名
      var jqOn = state.showFest && state.filters.jq !== false
        && info.lunar.jieQi && Festivals.jieqiVisible(info.lunar.jieQi);
      // 静斋（十斋日等）不占正节位置：有正节时最多额外带一条弱化显示
      var loud = fs.filter(function (f) { return !f.quiet; });
      var quietFs = fs.filter(function (f) { return f.quiet; });
      var quietShown = 0;

      // 按历法把节日分到各自的行，避免藏历节日挤到农历行里误导
      var festLunar = loud.filter(function (f) { return f.calendar === 'lunar'; });
      var festTib = loud.filter(function (f) { return f.calendar === 'tibetan'; });
      var shownLunar = null, shownTib = null;

      if (state.showLunar) {
        if (jqOn) {
          inner += row('jq', '农·' + esc(info.lunar.jieQi),
            mark('diamond jq', '节气 ' + info.lunar.jieQi));
        } else if (festLunar.length) {
          shownLunar = festLunar[0];
          inner += row('ln isfest', '农·' + festText(shownLunar),
            festMark(shownLunar));
        } else {
          inner += row('ln', '农·' + esc(info.lunar.short));
        }
      }

      // 藏历行：每行都带“藏”标识，与农历区分；月初显示月名
      if (state.showTibetan && info.tibetan) {
        var T = info.tibetan;
        var tTxt = T.day === 1
          ? (T.monthLeap ? '闰' : '') + T.monthTheme + '月'
          : T.dayLabel;
        inner += row('tn', '藏·' + tTxt);

        // 藏历节日单独成行（蓝色），与农历节日在视觉上区分历法
        if (festTib.length) {
          shownTib = festTib[0];
          inner += row('fntib',
            '藏·' + festText(shownTib)
              + (festTib.length > 1 ? ' +' + (festTib.length - 1) : ''),
            festMark(shownTib),
            festTib.map(function (f) { return f.name; }).join('、'));
        }
      }

      // 仍有余量时，把没显示出来的正节折叠成一行（按各自历法加前缀）
      var rest = loud.filter(function (f) { return f !== shownLunar && f !== shownTib; });
      if (rest.length) {
        var rp = rest[0].calendar === 'tibetan' ? '藏·' : '农·';
        inner += row('fnames',
          rp + festText(rest[0]) + (rest.length > 1 ? ' +' + (rest.length - 1) : ''),
          festMark(rest[0]),
          loud.map(function (f) { return f.name; }).join('、'));
      }

      // 静斋：每格最多一条，斜体弱化，不挤占正节位置
      if (quietFs.length && !quietShown) {
        var qf = quietFs[0];
        inner += row('fnames quiet',
          (qf.calendar === 'tibetan' ? '藏·' : '农·') + esc(qf.short || qf.name),
          festMark(qf), qf.name);
        quietShown++;
      }

      html += '<div class="' + cls.join(' ') + '" data-date="' + Cal.ymd(d) + '">' + inner + '</div>';
    }
    $('#grid').innerHTML = html;

    $$('#grid .cell').forEach(function (el) {
      el.addEventListener('click', function () {
        var parts = el.getAttribute('data-date').split('-').map(Number);
        state.selected = new Date(parts[0], parts[1] - 1, parts[2]);
        // 点到跨月日期时跟随切换
        if (parts[1] - 1 !== state.cursor.getMonth()) {
          state.cursor = new Date(parts[0], parts[1] - 1, 1);
        }
        renderGrid();
        renderDetail();
      });
    });
  }

  /* ---------------- 侧栏详情 ---------------- */
  function renderDetail() {
    var d = Cal.info(state.selected);
    var L = d.lunar, T = d.tibetan;
    var isToday = Cal.sameDay(state.selected, today);

    var html = '<div class="date">' + (d.date.getMonth() + 1) + '月' + d.date.getDate() + '日'
      + '<span class="wd">' + WD[d.weekday] + (isToday ? ' · 今天' : '') + '</span></div>';

    html += '<div class="rows">';

    html += '<div class="row"><span class="k">农历</span><span class="v red">'
      + L.yearGanZhi + L.zodiac + '年 ' + L.monthLabel + L.dayLabel + '</span></div>';

    html += '<div class="row"><span class="k">干支</span><span class="v">'
      + L.yearGanZhi + '年 · ' + L.monthGanZhi + '月 · ' + L.dayGanZhi + '日</span></div>';

    if (T) {
      html += '<div class="row"><span class="k">藏历</span><span class="v blue">'
        + T.yearName + ' ' + T.monthLabel + '月（' + T.monthTheme + '月）' + T.dayLabel + '</span></div>';
      html += '<div class="row"><span class="k">绕迥</span><span class="v">第 ' + T.rabByung + ' 绕迥 第 ' + T.yearInCycle + ' 年 · '
        + T.gender + T.element + T.zodiac + '</span></div>';
      var flags = [];
      if (T.monthLeap) flags.push('闰月');
      if (T.dayLeap) flags.push('闰日');
      if (T.dayMiss) flags.push('缺日');
      if (flags.length) {
        html += '<div class="row"><span class="k">标记</span><span class="v">' + flags.join(' · ') + '</span></div>';
      }
    }

    var jqShow = L.jieQi && Festivals.jieqiVisible(L.jieQi);
    if (jqShow) {
      html += '<div class="row"><span class="k">节气</span><span class="v"><span class="chip jq">' + L.jieQi + '</span></span></div>';
    } else {
      html += '<div class="row"><span class="k">节气</span><span class="v" style="font-size:12.5px;color:var(--ink-2)">'
        + '下个：' + L.nextJieQi.name + '（' + fmtMd(L.nextJieQi.date) + '）</span></div>';
    }

    var fs = Festivals.festivalsOn(d).filter(typeOn);
    if (fs.length) {
      var introHtml = '';
      html += '<div class="row"><span class="k">节日</span><span class="v"><span class="chips">'
        + fs.map(function (f) {
          var chipCls = 'chip ' + (f.custom ? 'custom' : f.calendar);
          if (!f.custom) {
            if (f.calendar === 'jieqi') chipCls = 'chip jq';
            else if (f.category === 'han' || f.category === 'hanfast') chipCls = 'chip han';
            else if (f.category === 'tibspecial') chipCls = 'chip tibspecial';
            else if (f.category === 'solar') chipCls = 'chip solar';
          }
          if (f.quiet) chipCls += ' quiet';
          var icon = f.custom ? festIconHtml(f, 13) : '';
          var tip = f.intro ? esc(f.intro) : '';
          if (f.intro && f.custom) introHtml += '<div class="fintro"><b>' + esc(f.name) + '</b>：' + esc(f.intro) + '</div>';
          return '<span class="' + chipCls + '"' + (tip ? ' title="' + tip + '"' : '') + '>'
            + icon + esc(f.name) + '</span>';
        }).join('') + '</span></span></div>';
      if (introHtml) html += introHtml;
    }

    html += '</div>';

    html += '<div style="margin-top:14px;padding-top:13px;border-top:1px solid var(--line-soft)">';
    html += '<div class="yiji">';
    html += '<div class="col yi"><div class="lbl">宜</div><p>' + (d.yi.length ? d.yi.join(' ') : '—') + '</p></div>';
    html += '<div class="col ji"><div class="lbl">忌</div><p>' + (d.ji.length ? d.ji.join(' ') : '—') + '</p></div>';
    html += '</div>';
    html += '<div style="display:flex;gap:16px;margin-top:11px;font-size:12px;color:var(--ink-3)">'
      + '<span>冲 ' + d.chong + '</span><span>煞' + d.sha + '</span><span>' + d.wuXing + '</span></div>';
    html += '</div>';

    // 一键把当前日期带入表单，省去手填月日
    html += '<div class="quickadd"><span class="lbl">这天设为节日</span>'
      + '<button class="btn ghost sm" data-quick="lunar">按农历</button>'
      + '<button class="btn ghost sm" data-quick="tibetan">按藏历</button></div>';

    $('#detail').innerHTML = html;
  }

  /** 把选中日期的农历/藏历月日填进表单，并跳到表单区 */
  function quickAdd(cal) {
    var d = Cal.info(state.selected);
    var month, day, leap = false;
    if (cal === 'lunar') {
      month = d.lunar.month; day = d.lunar.day; leap = !!d.lunar.leap;
    } else {
      if (!d.tibetan) { toast('该日期超出藏历数据范围'); return; }
      month = d.tibetan.month; day = d.tibetan.day; leap = !!d.tibetan.monthLeap;
    }
    resetForm();
    $('#fCal').value = cal;
    buildSelects();
    $('#fMonth').value = String(month);
    $('#fDay').value = String(day);
    $('#fLeap').checked = leap;
    document.getElementById('p-fest').scrollIntoView({ behavior: 'smooth', block: 'start' });
    setTimeout(function () { $('#fName').focus(); }, 350);
    toast('已填入 ' + (cal === 'lunar' ? '农历' : '藏历') + month + '月' + day + '日，填名称即可');
  }

  function fmtMd(s) {
    var p = s.split('-');
    return Number(p[1]) + '月' + Number(p[2]) + '日';
  }

  /* ---------------- 提醒渲染 ---------------- */
  function remItemHtml(r, compact, remindToday) {
    var days = r.daysLeft;
    var d = r.targetDate;
    var tgt = Cal.info(d);
    var meta = [];
    if (r.rule.calendar === 'lunar') meta.push('农历' + tgt.lunar.monthLabel + tgt.lunar.dayLabel);
    else if (r.rule.calendar === 'tibetan' && tgt.tibetan) meta.push('藏历' + (tgt.tibetan.monthLeap ? '闰' : '') + tgt.tibetan.monthLabel + '月' + tgt.tibetan.dayLabel);
    else if (r.rule.calendar === 'jieqi' && tgt.lunar.jieQi) meta.push('节气' + tgt.lunar.jieQi);
    meta.push('公历' + (d.getMonth() + 1) + '/' + d.getDate());

    var dLabel, dUnit;
    if (days === 0) { dLabel = '今天'; dUnit = ''; }
    else if (days === 1) { dLabel = '明天'; dUnit = ''; }
    else { dLabel = days; dUnit = '天后'; }

    var cal = r.rule.calendar;
    var bdg, bcls;
    if (cal === 'jieqi') { bcls = 'jq'; bdg = '节气'; }
    else if (r.rule.category === 'han' || r.rule.category === 'hanfast') { bcls = 'han'; bdg = '汉传'; }
    else if (r.rule.category === 'tibspecial') { bcls = 'tibspecial'; bdg = '藏传'; }
    else if (r.rule.category === 'solar' || cal === 'solar') { bcls = 'solar'; bdg = '公历'; }
    else if (cal === 'lunar') { bcls = 'lunar'; bdg = '农'; }
    else { bcls = 'tibetan'; bdg = '藏'; }
    return '<div class="rem-item' + (days <= 1 ? ' hot' : '') + (r.rule.level === 'quiet' ? ' quiet' : '') + '">'
      + '<div class="rem-d"><b>' + dLabel + '</b>' + (dUnit ? '<span>' + dUnit + '</span>' : '') + '</div>'
      + '<div class="rem-b"><div class="nm">' + esc(r.rule.name)
      + '<span class="badge ' + bcls + '">' + bdg + '</span>'
      + (remindToday ? '<span class="badge" style="background:var(--green);color:#fff">今天提醒</span>' : '')
      + '</div><div class="mt">' + meta.join(' · ') + '</div>'
      + (r.rule.intro ? '<div class="mt">' + esc(r.rule.intro) + '</div>' : '')
      + '</div></div>';
  }

  function renderReminders() {
    var byType = function (r) { return typeOn(r.rule); };
    var side = Festivals.nextList(today, 45).filter(byType)
      .filter(function (r) { return r.rule.level !== 'quiet'; });
    var remindToday = {};
    Festivals.upcoming(today, 1).filter(byType).forEach(function (r) { remindToday[r.rule.id] = true; });

    $('#remSide').innerHTML = side.length
      ? side.slice(0, 8).map(function (r) { return remItemHtml(r, true, remindToday[r.rule.id]); }).join('')
      : '<div class="empty">近期没有节日</div>';

    var full = Festivals.nextList(today, 180).filter(byType)
      .filter(function (r) { return r.rule.level !== 'quiet'; });
    $('#remFull').innerHTML = full.length
      ? full.map(function (r) { return remItemHtml(r, false, remindToday[r.rule.id]); }).join('')
      : '<div class="empty">未来 180 天没有节日</div>';
    $('#remDesc').textContent = '共 ' + full.length + ' 个节日，按日期排序。带「今天提醒」标记的是你今天该被提醒的。';
  }

  /* ---------------- 节日管理 ---------------- */
  var REMIND_OPTS = [0, 1, 3, 7, 15, 30];

  function buildSelects() {
    var cal = $('#fCal').value;
    var mSel = $('#fMonth');
    var names = cal === 'lunar'
      ? ['正月', '二月', '三月', '四月', '五月', '六月', '七月', '八月', '九月', '十月', '冬月', '腊月']
      : ['一月（神变）', '二月（苦行）', '三月（具香）', '四月（萨嘎）', '五月（作净）', '六月（明净）',
        '七月（具醉）', '八月（具贤）', '九月（天降）', '十月（持众）', '十一月（庄严）', '十二月（满意）'];
    var cur = mSel.value;
    mSel.innerHTML = names.map(function (n, i) {
      return '<option value="' + (i + 1) + '">' + n + '</option>';
    }).join('');
    if (cur && cur !== '0') mSel.value = cur;

    var dSel = $('#fDay');
    var dCur = dSel.value;
    var days = ['初一', '初二', '初三', '初四', '初五', '初六', '初七', '初八', '初九', '初十',
      '十一', '十二', '十三', '十四', '十五', '十六', '十七', '十八', '十九', '二十',
      '廿一', '廿二', '廿三', '廿四', '廿五', '廿六', '廿七', '廿八', '廿九', '三十'];
    dSel.innerHTML = days.map(function (n, i) {
      return '<option value="' + (i + 1) + '">' + n + '</option>';
    }).join('');
    if (dCur) dSel.value = dCur;
  }

  function buildRemindChecks() {
    $('#fRemind').innerHTML = REMIND_OPTS.map(function (n) {
      var checked = n === 0 || n === 1 ? ' checked' : '';
      return '<label><input type="checkbox" value="' + n + '"' + checked + '> '
        + (n === 0 ? '当天' : n + ' 天前') + '</label>';
    }).join('');
  }

  function renderCustomList() {
    var list = Festivals.getCustom();
    $('#customList').innerHTML = list.length ? list.map(function (c) {
      var type = c.type === 'memorial' ? 'memorial' : 'birthday';
      var typeName = type === 'memorial' ? '纪念日' : '生日';
      var calName = c.calendar === 'lunar' ? '农历' : '藏历';
      var when = c.everyMonth ? '每月' : calName + (c.month) + '月';
      when += c.day + '日' + (c.leap ? '（仅闰月）' : '');
      var rem = (c.remindDays || [0]).map(function (n) { return n === 0 ? '当天' : n + '天前'; }).join('、');
      return '<div class="ritem' + (c.enabled === false ? ' off' : '') + '">'
        + '<div class="nm"><div class="t">' + festIconHtml(c, 15) + esc(c.name)
        + ' <span class="tag ' + type + '">' + typeName + '</span></div>'
        + '<div class="s">' + when + ' · 提醒 ' + rem + '</div></div>'
        + '<div class="ops">'
        + '<button class="btn ghost sm" data-act="toggle" data-id="' + c.id + '">' + (c.enabled === false ? '启用' : '停用') + '</button>'
        + '<button class="btn ghost sm" data-act="edit" data-id="' + c.id + '">编辑</button>'
        + '<button class="btn danger sm" data-act="del" data-id="' + c.id + '">删除</button>'
        + '</div></div>';
    }).join('') : '<div class="empty">还没有自定义节日</div>';

    $$('#customList [data-act]').forEach(function (b) {
      b.addEventListener('click', function () {
        var id = b.getAttribute('data-id');
        var act = b.getAttribute('data-act');
        if (act === 'del') {
          if (!confirm('确定删除这个节日？')) return;
          Festivals.removeRule(id);
          toast('已删除');
        } else if (act === 'toggle') {
          var c = Festivals.getCustom().find(function (x) { return x.id === id; });
          Festivals.updateRule(id, { enabled: c.enabled === false });
          toast('已更新');
        } else if (act === 'edit') {
          startEdit(id);
          return;
        }
        renderCustomList();
        renderReminders();
        renderGrid();
        renderDetail();
      });
    });
  }

  /* 内置节日分组：按 category 归组，避免 calendar:'jieqi' 之类没有对应桶时报错 */
  var BUILTIN_GROUPS = [
    { key: 'lunar', title: '农历传统节日' },
    { key: 'tibetan', title: '藏历传统节日' },
    { key: 'jieqi', title: '二十四节气' },
    { key: 'han', title: '汉传佛教节日' },
    { key: 'hanfast', title: '汉传佛教每月斋日' },
    { key: 'tibspecial', title: '藏传佛教殊胜日' },
    { key: 'solar', title: '公历节日与假期' }
  ];
  function builtinGroup(b) {
    if (b.category) {
      for (var i = 0; i < BUILTIN_GROUPS.length; i++)
        if (BUILTIN_GROUPS[i].key === b.category) return b.category;
    }
    if (b.calendar === 'tibetan') return 'tibetan';
    if (b.calendar === 'jieqi') return 'jieqi';
    if (b.calendar === 'solar') return 'solar';
    return 'lunar';
  }
  function remindDaysText(rd) {
    if (!Array.isArray(rd) || !rd.length) return '不提醒';
    return rd.map(function (n) { return n === 0 ? '当天' : n + '天前'; }).join('、');
  }
  function builtinTag(b) {
    var cat = b.category || builtinGroup(b);
    if (cat === 'jieqi') return { cls: 'jq', text: '节气' };
    if (cat === 'han') return { cls: 'han', text: '汉传' };
    if (cat === 'hanfast') return { cls: 'hanfast', text: '斋日' };
    if (cat === 'tibspecial') return { cls: 'tibspecial', text: '藏传' };
    if (cat === 'solar' || b.calendar === 'solar') return { cls: 'solar', text: '公历' };
    if (b.calendar === 'tibetan') return { cls: 'tibetan', text: '藏' };
    return { cls: 'lunar', text: '农' };
  }

  function renderBuiltinList() {
    var groups = {};
    BUILTIN_GROUPS.forEach(function (g) { groups[g.key] = []; });
    Festivals.builtin.forEach(function (b) {
      var k = builtinGroup(b);
      if (!groups[k]) groups[k] = [];
      groups[k].push(b);
    });
    $('#builtinCnt').textContent = '共 ' + Festivals.builtin.length + ' 条';

    function block(title, arr) {
      if (!arr.length) return '';
      return '<h4 class="grp">' + title + '</h4>' + arr.map(function (b) {
        var off = Festivals.isDisabled(b.id);
        var eff = Festivals.builtinEffective(b.id);
        var d = Festivals.describe(eff);
        var tag = builtinTag(b);
        var isQuiet = b.level === 'quiet';
        var custom = Festivals.builtinRemind(b.id);
        var rd = eff.remindDays === undefined ? [0] : eff.remindDays;
        var rtxt = remindDaysText(rd);
        if (custom && custom.remindTime) rtxt += ' ' + custom.remindTime;
        return '<div class="ritem' + (off ? ' off' : '') + (isQuiet ? ' quiet' : '') + '">'
          + '<div class="nm"><div class="t">' + esc(b.name)
          + ' <span class="tag ' + tag.cls + '">' + tag.text + '</span></div>'
          + '<div class="s">' + esc(d.when) + ' · 提醒 ' + esc(rtxt)
          + (custom ? ' · 已自定义' : '') + '</div>'
          + (eff.intro ? '<div class="s fintro">' + esc(eff.intro) + '</div>' : '')
          + '</div>'
          + '<div class="ops"><button class="btn ghost sm" data-bid="' + b.id + '">'
          + (off ? '启用' : '停用') + '</button></div></div>';
      }).join('');
    }

    $('#builtinList').innerHTML = BUILTIN_GROUPS.map(function (g) {
      return block(g.title, groups[g.key] || []);
    }).join('');

    $$('#builtinList [data-bid]').forEach(function (b) {
      b.addEventListener('click', function () {
        var id = b.getAttribute('data-bid');
        Festivals.setDisabled(id, !Festivals.isDisabled(id));
        renderBuiltinList();
        renderReminders();
        renderGrid();
        renderDetail();
        renderToday();
      });
    });
  }

  function startEdit(id) {
    var c = Festivals.getCustom().find(function (x) { return x.id === id; });
    if (!c) return;
    state.editingId = id;
    $('#fCal').value = c.calendar;
    buildSelects();
    $('#fMonth').value = c.month || 1;
    $('#fDay').value = c.day;
    $('#fName').value = c.name;
    if ($('#fKind')) $('#fKind').value = c.type === 'memorial' ? 'memorial' : 'birthday';
    $('#fLeap').checked = !!c.leap;
    $('#fEvery').checked = !!c.everyMonth;
    $$('#fRemind input').forEach(function (inp) {
      inp.checked = (c.remindDays || [0]).indexOf(Number(inp.value)) >= 0;
    });
    $('#formTitle').textContent = '编辑节日';
    $('#btnSaveFest').textContent = '保存修改';
    $('#btnCancelEdit').style.display = '';
    document.getElementById('p-fest').scrollIntoView({ behavior: 'smooth', block: 'start' });
    setTimeout(function () { $('#fName').focus(); }, 350);
  }

  function resetForm() {
    state.editingId = null;
    $('#fName').value = '';
    if ($('#fKind')) $('#fKind').value = 'birthday';
    $('#fLeap').checked = false;
    $('#fEvery').checked = false;
    $$('#fRemind input').forEach(function (inp) {
      inp.checked = inp.value === '0' || inp.value === '1';
    });
    $('#formTitle').textContent = '添加自定义节日';
    $('#btnSaveFest').textContent = '保存';
    $('#btnCancelEdit').style.display = 'none';
  }

  function saveFest() {
    var name = $('#fName').value.trim();
    if (!name) { toast('请填写节日名称'); $('#fName').focus(); return; }

    var remindDays = $$('#fRemind input:checked').map(function (i) { return Number(i.value); });
    if (!remindDays.length) remindDays = [0];

    var payload = {
      calendar: $('#fCal').value,
      type: ($('#fKind') && $('#fKind').value === 'memorial') ? 'memorial' : 'birthday',
      month: Number($('#fMonth').value),
      day: Number($('#fDay').value),
      name: name,
      remindDays: remindDays.sort(function (a, b) { return a - b; }),
      leap: $('#fLeap').checked,
      everyMonth: $('#fEvery').checked,
      level: 'custom'
    };
    payload.icon = payload.type;

    if (state.editingId) {
      Festivals.updateRule(state.editingId, payload);
      toast('已保存修改');
    } else {
      payload.enabled = true;
      Festivals.addRule(payload);
      toast('已添加');
    }
    resetForm();
    renderCustomList();
    renderReminders();
    renderGrid();
    renderDetail();
  }

  /* ---------------- 初始化 ---------------- */
  function init() {
    // 页内跳转（内容都在同一页，仅滚动定位）
    $$('.jump').forEach(function (b) {
      b.addEventListener('click', function () {
        var el = document.getElementById(b.getAttribute('data-jump'));
        if (el) el.scrollIntoView({ behavior: 'smooth', block: 'start' });
      });
    });

    // 图例开关：点击箭头切换对应节日/节气的显示，日历、详情、提醒同步
    $$('.legend .lg-item').forEach(function (b) {
      b.addEventListener('click', function () {
        var k = b.getAttribute('data-filter');
        state.filters[k] = !state.filters[k];
        b.setAttribute('aria-pressed', state.filters[k] ? 'true' : 'false');
        renderToday();
        renderGrid();
        renderDetail();
        renderReminders();
        toast(FILTER_NAME[k] + (state.filters[k] ? '已显示' : '已隐藏'));
      });
    });

    // 详情卡快捷带入（事件委托，详情卡会重绘）
    $('#detail').addEventListener('click', function (e) {
      var b = e.target.closest('[data-quick]');
      if (b) quickAdd(b.getAttribute('data-quick'));
    });

    // 导航
    $('#btnPrev').addEventListener('click', function () {
      state.cursor = new Date(state.cursor.getFullYear(), state.cursor.getMonth() - 1, 1);
      renderGrid();
    });
    $('#btnNext').addEventListener('click', function () {
      state.cursor = new Date(state.cursor.getFullYear(), state.cursor.getMonth() + 1, 1);
      renderGrid();
    });
    $('#btnToday').addEventListener('click', function () {
      state.cursor = new Date(today.getFullYear(), today.getMonth(), 1);
      state.selected = today;
      renderGrid();
      renderDetail();
    });

    // 显示开关
    $('#showLunar').addEventListener('change', function (e) {
      state.showLunar = e.target.checked;
      renderGrid();
    });
    $('#showTibetan').addEventListener('change', function (e) {
      state.showTibetan = e.target.checked;
      renderGrid();
    });
    $('#showFest').addEventListener('change', function (e) {
      state.showFest = e.target.checked;
      renderGrid();
    });

    // 表单
    $('#fCal').addEventListener('change', buildSelects);
    buildSelects();
    buildRemindChecks();
    $('#btnSaveFest').addEventListener('click', saveFest);
    $('#btnCancelEdit').addEventListener('click', function () {
      resetForm();
    });

    // 导出/导入
    $('#btnExport').addEventListener('click', function () {
      var data = JSON.stringify(Festivals.getCustom(), null, 2);
      var blob = new Blob([data], { type: 'application/json' });
      var a = document.createElement('a');
      a.href = URL.createObjectURL(blob);
      a.download = '自定义节日-' + Cal.ymd(today) + '.json';
      a.click();
      toast('已导出');
    });
    $('#btnImport').addEventListener('click', function () { $('#fileImport').click(); });
    $('#fileImport').addEventListener('change', function (e) {
      var f = e.target.files[0];
      if (!f) return;
      var reader = new FileReader();
      reader.onload = function () {
        try {
          var arr = JSON.parse(reader.result);
          if (!Array.isArray(arr)) throw new Error('格式不对');
          var n = 0;
          arr.forEach(function (c) {
            if (!c.name || !c.day) return;
            delete c.id;
            c.enabled = true;
            Festivals.addRule(c);
            n++;
          });
          renderCustomList();
          renderReminders();
          toast('已导入 ' + n + ' 条');
        } catch (err) {
          toast('导入失败：' + err.message);
        }
      };
      reader.readAsText(f);
      e.target.value = '';
    });

    // 配色切换
    loadPalette();
    applyPalette();
    $('#paletteSel').addEventListener('change', function () {
      state.palette = $('#paletteSel').value;
      applyPalette();
      savePalette();
      toast('配色已切换为' + $('#paletteSel').selectedOptions[0].text);
    });

    // 背景切换：下拉选主题，左右按钮在该主题图片池里翻页
    loadBgPref();
    var themeSel = $('#bgTheme');
    themeSel.value = state.bgMode;
    var bgToggle = $('#bgToggle');
    var bgBar = $('#bgBar');
    function syncBgToggle() {
      bgToggle.setAttribute('aria-pressed', state.bgOn ? 'true' : 'false');
      bgBar.classList.toggle('off', !state.bgOn);
    }
    function syncBgHint() {
      var autoHint = $('#bgAutoHint');
      autoHint.textContent = state.bgMode === 'auto' ? '每天自动换主题' : '';
      $('#bgCount').style.display = state.bgMode === 'auto' ? 'none' : '';
    }
    syncBgToggle();
    syncBgHint();
    bgToggle.addEventListener('click', function () {
      state.bgOn = !state.bgOn;
      syncBgToggle();
      saveBgPref();
      applyDailyBg();
      toast(state.bgOn ? '背景已显示' : '背景已隐藏');
    });
    themeSel.addEventListener('change', function () {
      state.bgMode = themeSel.value;
      state.bgPick = 0;
      saveBgPref();
      syncBgHint();
      applyDailyBg();
      toast(state.bgMode === 'auto' ? '背景恢复每日轮换' : '背景固定为' + (DAILY_THEMES.filter(function (t) { return t.key === state.bgMode; })[0] || {}).name);
    });
    $('#bgPrev').addEventListener('click', function () {
      if (state.bgMode === 'auto') { toast('先选一个主题才能翻页'); return; }
      state.bgPick = Math.max(0, state.bgPick - 1);
      saveBgPref();
      applyDailyBg();
    });
    $('#bgNext').addEventListener('click', function () {
      if (state.bgMode === 'auto') { toast('先选一个主题才能翻页'); return; }
      state.bgPick++;
      saveBgPref();
      applyDailyBg();
    });

    renderToday();
    renderGrid();
    applyDailyBg();
    renderDetail();
    renderReminders();
    renderCustomList();
    renderBuiltinList();
  }

  document.addEventListener('DOMContentLoaded', init);
})();