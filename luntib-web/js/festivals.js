/*!
 * festivals.js —— 节日与提醒引擎
 *
 * 规则对象结构：
 *   { id, calendar: 'lunar'|'tibetan'|'jieqi', month, day, leap?, name,
 *     short?, remindDays: [n...], enabled, custom }
 *
 * 农历 month 用正数表示月份序号；tibetan 用 1–12 月份序号；jieqi 用
 * name（节气名）匹配 lunar.jieQi。
 *
 * 扩展字段（内置规则与自定义规则都可使用）：
 *   months    [1,5,9]        限定月份列表（整月/多日规则）
 *   days      [8,14,15,...]  单月或每月的多个日期
 *   daysSmall [8,...,29]     小月（29 天）时替代 days 的日期列表
 *   byMonth   {1:[3,15],...} 按月份分别指定日期列表
 *   allDays   true           整月每一天都命中（月斋）
 *   lastDayFallback true     日期 30 落在 29 天的小月时回退到 29
 *   dup       字符串          同一节日在多个类别出现时的去重键（只提醒一次）
 *   category  'lunar'|'tibetan'|'jieqi'|'solar'|'han'|'hanfast'|'tibspecial'
 *   intro / introByMonth     节日介绍（按当前月份取对应介绍）
 *   type      'birthday'|'memorial'  自定义节日类型
 *
 * 公历规则（calendar: 'solar'）：
 *   month + day               固定公历日期（如元旦 1/1、国庆 10/1、圣诞 12/25）
 *   month + nthWeekday + weekday  某月第 n 个星期几（如母亲节 5 月第 2 个周日，
 *                          感恩节 11 月第 4 个周四）；weekday 0=周日…6=周六
 */
(function (global) {
  'use strict';

  var STORE_KEY = 'ltc.festivals.v1';

  var LUNAR_MONTHS = ['正月', '二月', '三月', '四月', '五月', '六月',
                      '七月', '八月', '九月', '十月', '冬月', '腊月'];
  var TIB_MONTHS = ['神变月', '苦行月', '具香月', '遍见月', '作净月', '明净月',
                    '具醉月', '具贤月', '天降月', '持众月', '庄严月', '满意月'];

  /* 莲花生大师每月初十应化事迹（来自《莲师应化》） */
  var LINGSHI = [
    '因陀罗王自大海将莲花生大师迎至宫中，立为太子，名：莲花生。',
    '莲花生大师现种种不可思议神变，舍弃国事。',
    '莲花生大师出家，拜阿难尊者为师，名：释迦狮子。',
    '莲花生大师调伏印度萨霍尔国土，成就无量寿佛，名：无死莲花生。',
    '莲花生大师被烈火焚烧而不死，调伏邬金国土。',
    '莲花生大师在印度菩提道场南部调伏外道，名：狮子吼。',
    '莲花生大师于西印度信度大海莲花中降诞，名：海生金刚。',
    '莲花生大师以神通力使大河水倒流，调伏外道，令彼等皈依佛法。',
    '莲花生大师将外道毒药化为甘露，放大光明，胜于千日，令外道皈依佛法，名：日光莲师。',
    '莲花生大师降伏无量不可思议天魔神众，令彼等皈依佛法。',
    '莲花生大师自尼泊尔入藏，调伏诸鬼神，在藏地译经弘法，名：莲花生。',
    '莲花生大师请印度五百大成就者印证将伏藏之密法，而后将诸多密法伏于藏地，名：怖畏金刚。教化圆满后前往罗刹国调伏众生，将罗刹国化为邬金刹土。'
  ];

  /* 功德倍增日：各月纪念日与倍数（来自《功德倍增日》） */
  var GONGDE = {
    1: { occ: '纪念释迦牟尼佛以神变降伏外道', mult: '100 倍', ten: '100 × 10 万倍' },
    2: { occ: '纪念释迦牟尼佛诞生', mult: '1000 倍', ten: '1000 × 10 万倍' },
    3: { occ: '纪念吉祥时轮法会', mult: '1 万倍', ten: '1 万 × 10 万倍' },
    4: { occ: '纪念释迦牟尼佛入胎、成道、涅槃', mult: '100 万个 10 万倍', ten: '1000 亿 × 10 万倍' },
    6: { occ: '纪念释迦牟尼佛为五比丘初传法轮', mult: '1000 万倍', ten: '1000 万 × 10 万倍' },
    9: { occ: '纪念释迦牟尼佛为五比丘初传法轮', mult: '1000 万个 100 倍', ten: '10 亿 × 10 万倍' }
  };

  function lingshiIntroMap() {
    var o = {};
    for (var m = 1; m <= 12; m++) {
      var g = GONGDE[m];
      o[m] = '藏历' + TIB_MONTHS[m - 1] + '初十，莲花生大师应化日：' + LINGSHI[m - 1] +
             (g ? '（本月初十功德 ' + g.ten + '）' : '（初十功德 10 万倍）');
    }
    return o;
  }

  function gongdeIntroMap() {
    var o = {};
    for (var m = 1; m <= 12; m++) {
      var g = GONGDE[m];
      var head = '藏历' + TIB_MONTHS[m - 1] +
        (g ? '：' + g.occ + '（本月功德 ' + g.mult + '）；' : '；') +
        '初十为莲花生大师吉日' + (g ? '，功德 ' + g.ten : '，功德 10 万倍') + '。';
      o[m] = head + '莲师应化：' + LINGSHI[m - 1];
    }
    return o;
  }

  /* ---------- 内置节日 ---------- */
  /* 说明：前 23 条保留原有顺序与字段（测试与既有配置以索引/ id 定位），
   * 新增节日一律追加在后面。 */
  var BUILTIN = [
    // 农历大节
    { id: 'l-spring', calendar: 'lunar', month: 1, day: 1, name: '春节', remindDays: [7, 3, 1, 0], level: 'major' },
    { id: 'l-lantern', calendar: 'lunar', month: 1, day: 15, name: '元宵节', aliases: ['灯节'], remindDays: [3, 1, 0], level: 'major',
      intro: '正月十五是佛教徒欢庆释迦牟尼降魔的节日（灯节），以各种灯、烛敬佛，灯火通宵达旦。自唐代起定为灯节，历代演化形成民间的元宵灯会。' },
    { id: 'l-dragon', calendar: 'lunar', month: 2, day: 2, name: '龙抬头', remindDays: [1, 0], level: 'minor' },
    { id: 'l-duanwu', calendar: 'lunar', month: 5, day: 5, name: '端午节', remindDays: [7, 3, 1, 0], level: 'major' },
    { id: 'l-qixi', calendar: 'lunar', month: 7, day: 7, name: '七夕', remindDays: [1, 0], level: 'minor' },
    { id: 'l-zhongyuan', calendar: 'lunar', month: 7, day: 15, name: '中元节', aliases: ['盂兰盆会'], remindDays: [1, 0], level: 'minor',
      intro: '农历七月十五，民间称中元节。佛教于此日举行盂兰盆会：据《盂兰盆经》，目犍连尊者以百味果粥供养十方僧，救拔亡母倒悬之苦，故又称佛欢喜日、盂兰盆节。' },
    { id: 'l-midautumn', calendar: 'lunar', month: 8, day: 15, name: '中秋节', remindDays: [7, 3, 1, 0], level: 'major' },
    { id: 'l-chongyang', calendar: 'lunar', month: 9, day: 9, name: '重阳节', remindDays: [3, 1, 0], level: 'major' },
    { id: 'l-laba', calendar: 'lunar', month: 12, day: 8, name: '腊八节', dup: 'laba', remindDays: [3, 1, 0], level: 'minor',
      intro: '农历十二月初八，俗称腊八节。相传释迦牟尼苦行六年后受牧女乳糜供养，于菩提树下夜睹明星悟道成佛；汉传佛寺每年腊月初八熬粥供佛，渐成吃腊八粥的民俗（《百丈清规》载腊月八日恭遇释迦如来成道之辰）。' },
    { id: 'l-xiaonian', calendar: 'lunar', month: 12, day: 23, name: '小年', remindDays: [3, 1, 0], level: 'minor' },
    { id: 'l-chuxi', calendar: 'lunar', month: 12, day: 30, name: '除夕', remindDays: [7, 3, 1, 0], level: 'major', lastDayFallback: true },

    // 藏历大节
    { id: 't-losar', calendar: 'tibetan', month: 1, day: 1, short: '藏历新年', name: '藏历新年（洛萨）', remindDays: [15, 7, 3, 1, 0], level: 'major' },
    { id: 't-monlam', calendar: 'tibetan', month: 1, day: 15, short: '神变节', name: '神变节（默朗钦莫）', remindDays: [7, 3, 1, 0], level: 'major' },
    { id: 't-saga', calendar: 'tibetan', month: 4, day: 15, name: '萨嘎达瓦节', remindDays: [15, 7, 3, 1, 0], level: 'major' },
    { id: 't-chokhor', calendar: 'tibetan', month: 6, day: 4, name: '转法轮节', remindDays: [7, 1, 0], level: 'major' },
    { id: 't-lhabab', calendar: 'tibetan', month: 9, day: 22, short: '天降节', name: '天降节（拉巴堆钦）', remindDays: [7, 3, 1, 0], level: 'major' },
    { id: 't-gan-den', calendar: 'tibetan', month: 10, day: 25, short: '燃灯节', name: '燃灯节（甘丹阿曲）', remindDays: [7, 3, 1, 0], level: 'major' },
    { id: 't-tsok-8', calendar: 'tibetan', month: 0, day: 8, name: '药师佛节日', remindDays: [0], level: 'minor', everyMonth: true,
      intro: '藏历每月初八，药师佛加持日，作何善恶成千倍，宜诵药师佛圣号与心咒、供灯祈愿。' },
    { id: 't-tsok-10', calendar: 'tibetan', month: 0, day: 10, name: '莲师荟供日', dup: 'tsok10', remindDays: [0], level: 'minor', everyMonth: true,
      intro: '藏历每月初十为莲花生大师荟供日，也是莲师功德倍增日（功德十万倍），宜作荟供、诵莲师心咒。',
      introByMonth: lingshiIntroMap() },
    { id: 't-tsok-15', calendar: 'tibetan', month: 0, day: 15, name: '阿弥陀佛节日', remindDays: [0], level: 'minor', everyMonth: true,
      intro: '藏历每月十五，阿弥陀佛加持日，作何善恶成百万倍，宜念佛、发愿往生净土。' },
    { id: 't-tsok-25', calendar: 'tibetan', month: 0, day: 25, name: '空行母荟供日', remindDays: [0], level: 'minor', everyMonth: true,
      intro: '藏历每月二十五，金刚亥母等十万空行母荟供日，作何善恶成十万倍。' },
    { id: 't-tsok-30', calendar: 'tibetan', month: 0, day: 30, name: '释迦牟尼佛节日', remindDays: [0], level: 'minor', everyMonth: true,
      intro: '藏历每月三十，释迦牟尼佛加持日，作何善恶成九亿倍，宜诵经、持戒、回向。' },

    // 二十四节气
    { id: 'jq-lichun', calendar: 'jieqi', name: '立春', category: 'jieqi', remindDays: [], level: 'minor', intro: '春季开始，万物复苏，东风解冻。' },
    { id: 'jq-yushui', calendar: 'jieqi', name: '雨水', category: 'jieqi', remindDays: [], level: 'minor', intro: '降雨渐多，冰雪融化，草木萌发。' },
    { id: 'jq-jingzhe', calendar: 'jieqi', name: '惊蛰', category: 'jieqi', remindDays: [], level: 'minor', intro: '春雷始鸣，蛰虫惊醒，春耕开始。' },
    { id: 'jq-chunfen', calendar: 'jieqi', name: '春分', category: 'jieqi', remindDays: [], level: 'minor', intro: '昼夜平分，寒暑均衡，春意正浓。' },
    { id: 'jq-qingming', calendar: 'jieqi', name: '清明', category: 'jieqi', remindDays: [], level: 'minor', intro: '气清景明，万物皆显，慎终追远。' },
    { id: 'jq-guyu', calendar: 'jieqi', name: '谷雨', category: 'jieqi', remindDays: [], level: 'minor', intro: '雨生百谷，春季最后一个节气。' },
    { id: 'jq-lixia', calendar: 'jieqi', name: '立夏', category: 'jieqi', remindDays: [], level: 'minor', intro: '夏季开始，万物繁茂，气温升高。' },
    { id: 'jq-xiaoman', calendar: 'jieqi', name: '小满', category: 'jieqi', remindDays: [], level: 'minor', intro: '夏熟作物籽粒渐满，雨水增多。' },
    { id: 'jq-mangzhong', calendar: 'jieqi', name: '芒种', category: 'jieqi', remindDays: [], level: 'minor', intro: '有芒之谷可种，仲夏农忙时节。' },
    { id: 'jq-xiazhi', calendar: 'jieqi', name: '夏至', category: 'jieqi', remindDays: [], level: 'minor', intro: '白昼最长，阳气至极，盛夏来临。' },
    { id: 'jq-xiaoshu', calendar: 'jieqi', name: '小暑', category: 'jieqi', remindDays: [], level: 'minor', intro: '天气渐热，暑气初盛，进入伏天。' },
    { id: 'jq-dashu', calendar: 'jieqi', name: '大暑', category: 'jieqi', remindDays: [], level: 'minor', intro: '一年中最热之时，湿热交蒸。' },
    { id: 'jq-liqiu', calendar: 'jieqi', name: '立秋', category: 'jieqi', remindDays: [], level: 'minor', intro: '秋季开始，暑去凉来，禾谷成熟。' },
    { id: 'jq-chushu', calendar: 'jieqi', name: '处暑', category: 'jieqi', remindDays: [], level: 'minor', intro: '暑气渐止，秋老虎将退，早晚转凉。' },
    { id: 'jq-bailu', calendar: 'jieqi', name: '白露', category: 'jieqi', remindDays: [], level: 'minor', intro: '露凝而白，天气转凉，秋意渐浓。' },
    { id: 'jq-qiufen', calendar: 'jieqi', name: '秋分', category: 'jieqi', remindDays: [], level: 'minor', intro: '昼夜再次平分，秋色过半。' },
    { id: 'jq-hanlu', calendar: 'jieqi', name: '寒露', category: 'jieqi', remindDays: [], level: 'minor', intro: '露气寒冷，将凝结成霜，深秋时节。' },
    { id: 'jq-shuangjiang', calendar: 'jieqi', name: '霜降', category: 'jieqi', remindDays: [], level: 'minor', intro: '天气渐冷，初霜出现，秋季最后一个节气。' },
    { id: 'jq-lidong', calendar: 'jieqi', name: '立冬', category: 'jieqi', remindDays: [], level: 'minor', intro: '冬季开始，万物收藏，天气转寒。' },
    { id: 'jq-xiaoxue', calendar: 'jieqi', name: '小雪', category: 'jieqi', remindDays: [], level: 'minor', intro: '气温下降，开始降雪，地未严寒。' },
    { id: 'jq-daxue', calendar: 'jieqi', name: '大雪', category: 'jieqi', remindDays: [], level: 'minor', intro: '降雪增多，仲冬时节，天寒地冻。' },
    { id: 'jq-dongzhi', calendar: 'jieqi', name: '冬至', category: 'jieqi', remindDays: [], level: 'minor', intro: '白昼最短，一阳初生，民间有冬至大如年之说。' },
    { id: 'jq-xiaohan', calendar: 'jieqi', name: '小寒', category: 'jieqi', remindDays: [], level: 'minor', intro: '天气寒冷，进入一年中最冷的三九前后。' },
    { id: 'jq-dahan', calendar: 'jieqi', name: '大寒', category: 'jieqi', remindDays: [], level: 'minor', intro: '一年中最冷之时，二十四节气之末，年味渐浓。' },

    // 汉传佛教节日（农历日期以《2026 佛历日历》为对照）
    { id: 'h-mile', calendar: 'lunar', month: 1, day: 1, name: '弥勒菩萨圣诞', category: 'han', aliases: ['弥勒佛圣诞'], remindDays: [0], level: 'major',
      intro: '农历正月初一，弥勒菩萨圣诞。弥勒菩萨现居兜率内院，将于未来成佛，寺院此日多举行祝圣法会。' },
    { id: 'h-dingguang', calendar: 'lunar', month: 1, day: 6, name: '定光佛圣诞', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历正月初六，定光古佛圣诞。定光佛即燃灯佛，曾为释迦牟尼佛授记。' },
    { id: 'h-shengchang', calendar: 'lunar', month: 1, day: 12, name: '净宗七祖省常法师圆寂日', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历正月十二，净土宗七祖省常法师圆寂纪念日。法师在杭州结净行社，专修念佛。' },
    { id: 'h-ouyi', calendar: 'lunar', month: 1, day: 21, name: '净宗九祖蕅益法师圆寂日', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历正月廿一，净土宗九祖蕅益大师圆寂纪念日。大师著有《弥陀要解》，为净土宗重要典籍。' },
    { id: 'h-chujia', calendar: 'lunar', month: 2, day: 8, name: '释迦牟尼佛出家日', category: 'han', remindDays: [1, 0], level: 'major',
      intro: '农历二月初八，释迦牟尼佛出家纪念日。太子悉达多舍王位、逾城出家，求证解脱之道。' },
    { id: 'h-huineng', calendar: 'lunar', month: 2, day: 9, name: '六祖慧能圣诞', category: 'han', aliases: ['禅宗六祖慧能大师诞辰'], remindDays: [0], level: 'minor',
      intro: '农历二月初九，禅宗六祖慧能大师诞辰。大师以“本来无一物”得法，弘法曹溪，著有《坛经》。' },
    { id: 'h-niepan', calendar: 'lunar', month: 2, day: 15, name: '释迦牟尼佛涅槃日', category: 'han', aliases: ['涅槃节'], remindDays: [1, 0], level: 'major',
      intro: '汉传佛教以农历二月十五为释迦牟尼佛涅槃节，纪念佛陀示现入灭、遗教住世。' },
    { id: 'h-guanyin-sheng', calendar: 'lunar', month: 2, day: 19, name: '观世音菩萨圣诞', category: 'han', aliases: ['观音诞'], remindDays: [1, 0], level: 'major',
      intro: '农历二月十九，观世音菩萨圣诞。观音菩萨寻声救苦、大慈大悲，此日寺院多举行祝圣与放生法会。' },
    { id: 'h-puxian', calendar: 'lunar', month: 2, day: 21, name: '普贤菩萨圣诞', category: 'han', remindDays: [1, 0], level: 'major',
      intro: '农历二月廿一，普贤菩萨圣诞。普贤菩萨以十大愿王著称，与文殊菩萨同为释迦牟尼佛胁侍。' },
    { id: 'h-yongming', calendar: 'lunar', month: 2, day: 26, name: '净宗六祖永明法师圆寂日', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历二月廿六，净土宗六祖永明延寿大师圆寂纪念日。大师倡导禅净双修，著有《宗镜录》。' },
    { id: 'h-zhunti', calendar: 'lunar', month: 3, day: 16, name: '准提菩萨圣诞', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历三月十六，准提菩萨圣诞。准提菩萨为观音菩萨化身之一，以准提神咒广度众生。' },
    { id: 'h-wenshu', calendar: 'lunar', month: 4, day: 4, name: '文殊菩萨圣诞', category: 'han', remindDays: [1, 0], level: 'major',
      intro: '农历四月初四，文殊菩萨圣诞。文殊菩萨象征大智慧，手持慧剑，骑青狮，为诸菩萨之首。' },
    { id: 'h-fodan', calendar: 'lunar', month: 4, day: 8, name: '释迦牟尼佛圣诞', category: 'han', aliases: ['佛诞节', '浴佛节'], remindDays: [1, 0], level: 'major',
      intro: '农历四月初八，释迦牟尼佛圣诞，又称佛诞节、浴佛节。相传佛陀诞生时有九龙吐水沐浴其身，民间与寺院此日以香汤浴佛、供花斋戒，纪念这一殊胜日子。' },
    { id: 'h-shengan', calendar: 'lunar', month: 4, day: 14, name: '净宗十一祖省庵法师圆寂日', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历四月十四，净土宗十一祖省庵实贤大师圆寂纪念日。大师著有《劝发菩提心文》。' },
    { id: 'h-fojixiang', calendar: 'lunar', month: 4, day: 15, name: '佛吉祥日', category: 'han', aliases: ['世界佛陀日'], remindDays: [0], level: 'minor',
      intro: '世界佛教徒联谊会定公历五月月圆日、农历四月十五为“世界佛陀日”；中国佛教协会于 1990 年 5 月公告，定此日为中国汉传佛教的佛吉祥日，各大寺院举行盛大庆祝法会。' },
    { id: 'h-yaowang', calendar: 'lunar', month: 4, day: 28, name: '药王菩萨圣诞', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历四月廿八，药王菩萨圣诞。药王菩萨施药救病、燃身供佛，为医者与病苦众生所归依。' },
    { id: 'h-jialan', calendar: 'lunar', month: 5, day: 13, name: '伽蓝菩萨圣诞', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历五月十三，伽蓝菩萨圣诞。伽蓝菩萨即关圣帝君，为汉传寺院护法伽蓝。' },
    { id: 'h-weituo', calendar: 'lunar', month: 6, day: 3, name: '韦驮菩萨圣诞', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历六月初三，韦驮菩萨圣诞。韦驮菩萨为寺院护法，手持金刚杵，镇护道场。' },
    { id: 'h-guanyin-cheng', calendar: 'lunar', month: 6, day: 19, name: '观世音菩萨成道日', category: 'han', aliases: ['观音成道'], remindDays: [1, 0], level: 'major',
      intro: '农历六月十九，观世音菩萨成道纪念日。信众于此日诵经、持素、放生，以报菩萨慈恩。' },
    { id: 'h-lianchi', calendar: 'lunar', month: 7, day: 2, name: '净宗八祖莲池法师圆寂日', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历七月初二，净土宗八祖莲池袾宏大师圆寂纪念日。大师住持云栖寺，弘扬念佛法门。' },
    { id: 'h-jieliu', calendar: 'lunar', month: 7, day: 9, name: '净宗十祖截流法师圆寂日', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历七月初九，净土宗十祖截流大师圆寂纪念日。大师以念佛三昧化导众生。' },
    { id: 'h-dashizhi', calendar: 'lunar', month: 7, day: 13, name: '大势至菩萨圣诞', category: 'han', remindDays: [1, 0], level: 'major',
      intro: '农历七月十三，大势至菩萨圣诞。大势至菩萨以智慧光普照一切，与观音菩萨同为阿弥陀佛胁侍。' },
    { id: 'h-yulan', calendar: 'lunar', month: 7, day: 15, name: '盂兰盆节（佛欢喜日）', category: 'han', short: '盂兰盆节', dup: 'zhongyuan', aliases: ['佛欢喜日', '盂兰盆节'], remindDays: [0], level: 'minor',
      intro: '农历七月十五，佛欢喜日，又称盂兰盆节。盂兰盆为梵语译音，意为救倒悬：目犍连尊者以天眼观见亡母受苦，佛教于七月十五日以百味果粥供养十方僧，可令七世父母及现生父母解脱苦厄。' },
    { id: 'h-chengyuan', calendar: 'lunar', month: 7, day: 19, name: '净宗三祖承远法师圆寂日', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历七月十九，净土宗三祖承远大师圆寂纪念日。大师在衡山弘传念佛法门，苦行精进。' },
    { id: 'h-puan', calendar: 'lunar', month: 7, day: 21, name: '普庵祖师圣诞', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历七月廿一，普庵祖师圣诞。普庵印肃禅师为禅宗临济宗高僧，其“普庵咒”流传甚广。' },
    { id: 'h-longshu', calendar: 'lunar', month: 7, day: 24, name: '龙树菩萨圣诞', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历七月廿四，龙树菩萨圣诞。龙树菩萨为印度大乘佛教论师，著有《中论》《大智度论》等。' },
    { id: 'h-dizang', calendar: 'lunar', month: 7, day: 30, name: '地藏菩萨圣诞', category: 'han', lastDayFallback: true, remindDays: [1, 0], level: 'major',
      intro: '农历七月三十（小月廿九），地藏菩萨圣诞。地藏菩萨以“地狱不空，誓不成佛”的大愿著称，此日诵《地藏经》、供灯祈愿者众多。' },
    { id: 'h-huiyuan', calendar: 'lunar', month: 8, day: 6, name: '净宗初祖慧远法师圆寂日', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历八月初六，净土宗初祖慧远大师圆寂纪念日。大师在庐山东林寺结白莲社，共期西方，被尊为净土宗初祖。' },
    { id: 'h-randeng', calendar: 'lunar', month: 8, day: 22, name: '燃灯古佛圣诞', category: 'han', aliases: ['燃灯佛圣诞'], remindDays: [0], level: 'minor',
      intro: '农历八月廿二，燃灯古佛圣诞。燃灯佛为过去佛，曾为释迦牟尼佛授记。' },
    { id: 'h-guanyin-chu', calendar: 'lunar', month: 9, day: 19, name: '观世音菩萨出家日', category: 'han', aliases: ['观音出家'], remindDays: [1, 0], level: 'major',
      intro: '农历九月十九，观世音菩萨出家纪念日。信众此日持斋诵经、称念圣号，感念菩萨慈悲。' },
    { id: 'h-yaoshi', calendar: 'lunar', month: 9, day: 30, name: '药师佛圣诞', category: 'han', lastDayFallback: true, remindDays: [1, 0], level: 'major',
      intro: '农历九月三十（小月廿九），药师佛圣诞。药师琉璃光如来发十二大愿，愿为众生解除疾苦、消灾延寿，此日多诵《药师经》、称念佛号。' },
    { id: 'h-shaokang', calendar: 'lunar', month: 10, day: 3, name: '净宗五祖少康法师圆寂日', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历十月初三，净土宗五祖少康大师圆寂纪念日。大师以念佛化导众生，口称佛号时现佛光。' },
    { id: 'h-damo', calendar: 'lunar', month: 10, day: 5, name: '达摩祖师诞辰', category: 'han', aliases: ['菩提达摩圣诞'], remindDays: [0], level: 'minor',
      intro: '农历十月初五，禅宗初祖菩提达摩祖师诞辰。达摩祖师自天竺东来，面壁少林，开创东土禅宗。' },
    { id: 'h-yinguang', calendar: 'lunar', month: 11, day: 4, name: '净宗十三祖印光法师圆寂日', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历冬月初四，净土宗十三祖印光大师圆寂纪念日。大师弘扬净土、力倡因果，影响深远。' },
    { id: 'h-amituo', calendar: 'lunar', month: 11, day: 17, name: '阿弥陀佛圣诞', category: 'han', aliases: ['净宗二祖善导法师圆寂日'], remindDays: [1, 0], level: 'major',
      intro: '农历冬月十七，阿弥陀佛圣诞，同日也是净土宗二祖善导大师圆寂纪念日。阿弥陀佛为西方极乐世界教主，此日多举行念佛七、祝圣法会。' },
    { id: 'h-fazhao', calendar: 'lunar', month: 12, day: 1, name: '净宗四祖法照法师圆寂日', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历腊月初一，净土宗四祖法照大师圆寂纪念日。大师于五台山感见文殊、普贤，专修念佛三昧。' },
    { id: 'h-chengdao', calendar: 'lunar', month: 12, day: 8, name: '释迦牟尼佛成道日', category: 'han', dup: 'laba', aliases: ['成道节'], remindDays: [0], level: 'major',
      intro: '汉传佛教以农历十二月初八为释迦牟尼佛成道节：佛陀在菩提树下禅思悟道，佛教徒以百种果子煮粥供佛以示庆典，渐成腊八节民俗。' },
    { id: 'h-chewu', calendar: 'lunar', month: 12, day: 17, name: '净宗十二祖彻悟法师圆寂日', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历腊月十七，净土宗十二祖彻悟际醒大师圆寂纪念日。大师住持红螺寺，专弘净土法门。' },
    { id: 'h-huayan', calendar: 'lunar', month: 12, day: 29, name: '华严菩萨圣诞', category: 'han', remindDays: [0], level: 'minor',
      intro: '农历腊月廿九，华严菩萨圣诞。《华严经》为佛陀成道后首说之大经，华严菩萨表征一真法界。' },

    // 汉传佛教每月斋日
    { id: 'han-zhai-10', calendar: 'lunar', month: 0, everyMonth: true, category: 'hanfast', level: 'quiet',
      days: [1, 8, 14, 15, 18, 23, 24, 28, 29, 30],
      daysSmall: [1, 8, 14, 15, 18, 23, 24, 27, 28, 29],
      name: '十斋日', short: '十斋日', remindDays: [],
      intro: '又称准提斋。每月初一、初八、十四、十五、十八、廿三、廿四、廿八、廿九、三十（小月以廿七代三十）共十日持斋，诵经礼佛、戒杀放生，功德增上。' },
    { id: 'han-zhai-6', calendar: 'lunar', month: 0, everyMonth: true, category: 'hanfast', level: 'quiet',
      days: [8, 14, 15, 23, 29, 30],
      daysSmall: [8, 14, 15, 23, 28, 29],
      name: '六斋日', short: '六斋日', remindDays: [],
      intro: '每月初八、十四、十五、廿三、廿九、三十（小月为廿八、廿九）六日持八关斋戒，过午不食，清净身心。' },
    { id: 'han-zhai-dizang', calendar: 'lunar', month: 0, everyMonth: true, category: 'hanfast', level: 'quiet',
      days: [1, 18, 24, 28],
      name: '地藏斋', short: '地藏斋', remindDays: [],
      intro: '每月初一、十八、廿四、廿八四日，诵《地藏菩萨本愿经》、称念地藏菩萨圣号，回向历代宗亲与冤亲债主。' },
    { id: 'han-zhai-shuo', calendar: 'lunar', month: 0, everyMonth: true, category: 'hanfast', level: 'quiet',
      days: [1, 15],
      name: '朔望斋', short: '朔望斋', remindDays: [],
      intro: '每月初一（朔）与十五（望）两日持斋素食、礼佛诵经，养成定期修持的习惯。' },
    { id: 'han-zhai-yue', calendar: 'lunar', months: [1, 5, 9], allDays: true, category: 'hanfast', level: 'quiet',
      name: '月斋', short: '月斋', remindDays: [],
      intro: '农历正月、五月、九月为传统斋月（斋月），整月持斋素食、诵经行善，功德殊胜。' },
    { id: 'han-zhai-guanyin', calendar: 'lunar', category: 'hanfast', level: 'quiet',
      byMonth: {
        1: [8], 2: [7, 9, 19], 3: [3, 6, 13], 4: [22], 5: [3, 17],
        6: [16, 18, 19, 23], 7: [13], 8: [16], 9: [19, 23],
        10: [2], 11: [19, 24], 12: [8, 25]
      },
      name: '观音斋', short: '观音斋', remindDays: [],
      intro: '观音斋共二十二日，多与观世音菩萨圣诞、成道、出家等吉日相应：正月初八；二月初七、初九、十九；三月初三、初六、十三；四月廿二；五月初三、十七；六月十六、十八、十九、廿三；七月十三；八月十六；九月十九、廿三；十月初二；冬月十九、廿四；腊月初八、廿五。此日持斋、称念观世音菩萨圣号。' },

    // 藏传佛教殊胜日
    { id: 't-baji', calendar: 'tibetan', category: 'tibspecial', level: 'minor',
      byMonth: {
        1: [3, 15, 27], 2: [10, 22], 3: [5, 17, 29], 4: [12, 24],
        5: [7, 19], 6: [2, 14, 26], 7: [9, 21], 8: [4, 16, 28],
        9: [11, 23], 10: [6, 18, 30], 11: [1, 13, 25], 12: [8, 20]
      },
      name: '八吉同聚日', short: '八吉同聚', remindDays: [0],
      intro: '八吉同聚之日，八大吉祥海螺同聚，能得健康、长寿、福德、妙好、荣誉、善缘、广大财富以及息增怀诛四业成就，所作诸事吉祥。藏历各月日期不定：一月 3/15/27，二月 10/22，三月 5/17/29，四月 12/24，五月 7/19，六月 2/14/26，七月 9/21，八月 4/16/28，九月 11/23，十月 6/18/30，十一月 1/13/25，十二月 8/20。' },
    { id: 't-jiuxiong', calendar: 'tibetan', category: 'tibspecial', level: 'minor',
      byMonth: {
        1: [13], 2: [11], 3: [9], 4: [7], 5: [5], 6: [3],
        7: [29], 8: [27], 9: [25], 10: [23], 11: [21], 12: [19]
      },
      name: '九凶同聚日', short: '九凶同聚', remindDays: [0],
      intro: '九凶同聚之日，易出现短命、得病、毁誉、破财、怨敌、恐怖、事不成、受罚、失财等不吉，尤其忌讳嫁娶，宜多行善法、诵经回向。藏历各月日期：一月 13，二月 11，三月 9，四月 7，五月 5，六月 3，七月 29，八月 27，九月 25，十月 23，十一月 21，十二月 19。' },
    { id: 't-gongde', calendar: 'tibetan', month: 0, day: 10, everyMonth: true, dup: 'tsok10',
      category: 'tibspecial', level: 'minor', name: '功德倍增日', short: '功德倍增', remindDays: [0],
      intro: '藏历每月初十为莲花生大师吉日，功德十万倍；不同月份又逢释迦牟尼佛殊胜纪念日，功德倍增再乘相应倍数。',
      introByMonth: gongdeIntroMap() },

    // 公历节日与法定假期（category: 'solar'，独立成类，可单独配色/配图标）
    { id: 's-newyear', calendar: 'solar', category: 'solar', month: 1, day: 1, name: '元旦', remindDays: [3, 1, 0], level: 'major',
      intro: '公历 1 月 1 日，元旦，新年的第一天，中国法定节假日。' },
    { id: 's-valentine', calendar: 'solar', category: 'solar', month: 2, day: 14, name: '情人节', aliases: ['圣瓦伦丁节'], remindDays: [1, 0], level: 'minor',
      intro: '公历 2 月 14 日，情人节（圣瓦伦丁节），源于西方的爱情节日。' },
    { id: 's-women', calendar: 'solar', category: 'solar', month: 3, day: 8, name: '妇女节', aliases: ['国际劳动妇女节'], remindDays: [1, 0], level: 'minor',
      intro: '公历 3 月 8 日，国际劳动妇女节，纪念妇女争取平等权利的节日。' },
    { id: 's-tree', calendar: 'solar', category: 'solar', month: 3, day: 12, name: '植树节', remindDays: [0], level: 'minor',
      intro: '公历 3 月 12 日，中国植树节，倡导植树造林、绿化环境。' },
    { id: 's-april', calendar: 'solar', category: 'solar', month: 4, day: 1, name: '愚人节', remindDays: [0], level: 'minor',
      intro: '公历 4 月 1 日，愚人节，西方民间以玩笑互相捉弄的节日。' },
    { id: 's-labor', calendar: 'solar', category: 'solar', month: 5, day: 1, name: '劳动节', aliases: ['五一国际劳动节'], remindDays: [3, 1, 0], level: 'major',
      intro: '公历 5 月 1 日，国际劳动节，中国法定节假日。' },
    { id: 's-youth', calendar: 'solar', category: 'solar', month: 5, day: 4, name: '青年节', remindDays: [0], level: 'minor',
      intro: '公历 5 月 4 日，中国青年节。' },
    { id: 's-mother', calendar: 'solar', category: 'solar', month: 5, nthWeekday: 2, weekday: 0, name: '母亲节', remindDays: [1, 0], level: 'minor',
      intro: '公历 5 月第二个星期日，母亲节，向母亲表达感恩的节日。' },
    { id: 's-children', calendar: 'solar', category: 'solar', month: 6, day: 1, name: '儿童节', aliases: ['国际儿童节'], remindDays: [1, 0], level: 'minor',
      intro: '公历 6 月 1 日，国际儿童节。' },
    { id: 's-father', calendar: 'solar', category: 'solar', month: 6, nthWeekday: 3, weekday: 0, name: '父亲节', remindDays: [1, 0], level: 'minor',
      intro: '公历 6 月第三个星期日，父亲节，向父亲表达感恩的节日。' },
    { id: 's-cpc', calendar: 'solar', category: 'solar', month: 7, day: 1, name: '建党节', remindDays: [0], level: 'minor',
      intro: '公历 7 月 1 日，中国共产党成立纪念日。' },
    { id: 's-army', calendar: 'solar', category: 'solar', month: 8, day: 1, name: '建军节', remindDays: [0], level: 'minor',
      intro: '公历 8 月 1 日，中国人民解放军建军节。' },
    { id: 's-teacher', calendar: 'solar', category: 'solar', month: 9, day: 10, name: '教师节', remindDays: [1, 0], level: 'minor',
      intro: '公历 9 月 10 日，中国教师节，感念师恩。' },
    { id: 's-national', calendar: 'solar', category: 'solar', month: 10, day: 1, name: '国庆节', remindDays: [7, 3, 1, 0], level: 'major',
      intro: '公历 10 月 1 日，中华人民共和国国庆节，中国法定节假日。' },
    { id: 's-halloween', calendar: 'solar', category: 'solar', month: 10, day: 31, name: '万圣节前夜', short: '万圣节', aliases: ['万圣节'], remindDays: [0], level: 'minor',
      intro: '公历 10 月 31 日，万圣节前夜（Halloween），西方传统节日。' },
    { id: 's-thanksgiving', calendar: 'solar', category: 'solar', month: 11, nthWeekday: 4, weekday: 4, name: '感恩节', remindDays: [1, 0], level: 'minor',
      intro: '公历 11 月第四个星期四，感恩节，源于北美、感谢丰收与恩惠的节日。' },
    { id: 's-xmas-eve', calendar: 'solar', category: 'solar', month: 12, day: 24, name: '平安夜', remindDays: [1, 0], level: 'minor',
      intro: '公历 12 月 24 日，平安夜（圣诞夜）。' },
    { id: 's-christmas', calendar: 'solar', category: 'solar', month: 12, day: 25, name: '圣诞节', remindDays: [3, 1, 0], level: 'major',
      intro: '公历 12 月 25 日，圣诞节，纪念耶稣诞生的西方传统节日。' }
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
      // remindDays 显式空数组表示「不提醒」，保留下来；只有未提供时沿用内置默认
      if (cur.remindDays && !Array.isArray(cur.remindDays)) delete cur.remindDays;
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
    m._override = true;
    return m;
  }

  function activeRules() {
    return allRules().filter(function (r) {
      return r.enabled !== false && !isDisabled(r.id);
    }).map(withRemind);
  }

  function allRules() {
    return BUILTIN.concat(customCache.map(function (c) {
      var r = Object.assign({ custom: true, enabled: c.enabled !== false }, c);
      if (r.type !== 'birthday' && r.type !== 'memorial') r.type = 'birthday';
      if (!r.icon) r.icon = (r.type === 'memorial') ? 'memorial' : 'birthday';
      return r;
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

  /* ---------- 规则匹配 ---------- */

  function arrHas(arr, v) {
    for (var i = 0; i < arr.length; i++) if (arr[i] === v) return true;
    return false;
  }

  function dayListOf(rule, monthDays) {
    if (rule.allDays) return null;
    if (rule.daysSmall && monthDays === 29) return rule.daysSmall;
    if (rule.days && rule.days.length) return rule.days;
    if (typeof rule.day === 'number' && rule.day > 0) return [rule.day];
    return null;
  }

  function listMatches(rule, list, actualDay) {
    if (!list) return false;
    for (var i = 0; i < list.length; i++) {
      var dd = list[i];
      if (dd === actualDay) return true;
      if (dd === 30 && actualDay === 29 && rule.lastDayFallback) return true;
    }
    return false;
  }

  /** 判断某条规则是否命中这一天的历法数据 */
  function matches(rule, day) {
    if (rule.calendar === 'solar') {
      var sd = day.date;
      if (!sd || typeof sd.getMonth !== 'function') return false;
      var sm = sd.getMonth() + 1;
      if (rule.month && sm !== rule.month) return false;
      if (rule.nthWeekday) {
        if (sd.getDay() !== (rule.weekday || 0)) return false;
        return (Math.floor((sd.getDate() - 1) / 7) + 1) === rule.nthWeekday;
      }
      if (rule.weekday !== undefined && rule.weekday !== null)
        return sd.getDay() === rule.weekday;
      return sd.getDate() === rule.day;
    }
    if (rule.calendar === 'jieqi') {
      var LQ = day.lunar;
      if (!LQ) return false;
      var want = rule.jieqi || rule.name;
      return !!(want && LQ.jieQi === want);
    }
    if (rule.calendar === 'lunar') {
      var L = day.lunar;
      if (!L) return false;
      if (rule.months && rule.months.length) {
        if (!arrHas(rule.months, L.month)) return false;
      } else if (rule.byMonth) {
        if (!rule.byMonth[L.month]) return false;
      } else if (!rule.everyMonth && rule.month > 0) {
        if (L.month !== rule.month) return false;
      }
      if (rule.leap === true && !L.leap) return false;
      if (rule.allDays) return true;
      var list = rule.byMonth ? rule.byMonth[L.month] : dayListOf(rule, L.monthDays || 30);
      return listMatches(rule, list, L.day);
    }
    if (rule.calendar === 'tibetan') {
      var T = day.tibetan;
      if (!T) return false;
      if (rule.byMonth) {
        if (!rule.byMonth[T.month]) return false;
      } else if (rule.months && rule.months.length) {
        if (!arrHas(rule.months, T.month)) return false;
      } else if (!(rule.everyMonth || rule.month === 0 || rule.month === undefined)) {
        if (T.month !== rule.month) return false;
      }
      if (rule.leap === true && !T.monthLeap) return false;
      if (rule.leap === false && T.monthLeap) return false;
      if (rule.allDays) return true;
      var tl = rule.byMonth ? rule.byMonth[T.month] : dayListOf(rule, 30);
      return listMatches(rule, tl, T.day);
    }
    return false;
  }

  /* 整月规则（月斋）只在该月第一天参与提醒与列表，避免每天刷屏 */
  function matchForSchedule(rule, day) {
    if (!matches(rule, day)) return false;
    if (rule.allDays) {
      var L = day.lunar;
      if (!L && rule.calendar === 'lunar') return false;
      if (L && L.day !== 1) return false;
    }
    return true;
  }

  var LEVEL_PRI = { major: 0, minor: 1, custom: 1, quiet: 2 };

  function levelPri(r) {
    return LEVEL_PRI[r.level || 'custom'] !== undefined ? LEVEL_PRI[r.level || 'custom'] : 2;
  }

  function introFor(r, day) {
    var m = 0;
    if (r.calendar === 'lunar') m = day.lunar ? day.lunar.month : 0;
    else if (r.calendar === 'tibetan') m = day.tibetan ? day.tibetan.month : 0;
    if (r.introByMonth && m && r.introByMonth[m]) return r.introByMonth[m];
    return r.intro || '';
  }

  /** 收集某天命中的全部节日（按重要程度排序：major → minor/custom → quiet） */
  function festivalsOn(day) {
    var raw = [];
    activeRules().forEach(function (r, idx) {
      if (!matches(r, day)) return;
      raw.push({
        r: r, idx: idx,
        out: {
          id: r.id, name: r.name, short: r.short || r.name,
          calendar: r.calendar, level: r.level || 'custom', custom: !!r.custom,
          type: r.type || '', icon: r.icon || '',
          category: r.category || (r.custom ? 'custom' : (r.calendar || 'lunar')),
          intro: introFor(r, day),
          quiet: (r.level === 'quiet'),
          aliases: r.aliases || undefined
        }
      });
    });
    raw.sort(function (a, b) {
      var pa = levelPri(a.r), pb = levelPri(b.r);
      if (pa !== pb) return pa - pb;
      return a.idx - b.idx;
    });
    return raw.map(function (x) { return x.out; });
  }

  function ymdOf(d) {
    return d.getFullYear() + '-' + (d.getMonth() + 1) + '-' + d.getDate();
  }

  /**
   * 计算从 from 起 lookahead 天内的提醒
   * 返回 [{ rule, targetDate, daysLeft, info }]
   */
  function upcoming(from, lookahead) {
    var rules = activeRules();
    // 规则若有 0 天提醒，视为当天提醒；空数组视为不提醒
    var maxRemind = 0;
    rules.forEach(function (r) {
      var rd = r.remindDays === undefined ? [0] : r.remindDays;
      rd.forEach(function (n) { if (n > maxRemind) maxRemind = n; });
    });
    var horizon = Math.min(Math.max(lookahead, maxRemind + 1), 400);

    // 逐日扫描，记录规则命中日
    var hits = {};
    for (var i = 0; i <= horizon; i++) {
      var d = new Date(from.getFullYear(), from.getMonth(), from.getDate() + i);
      var day = global.Cal.info(d);
      rules.forEach(function (r) {
        if (!matchForSchedule(r, day)) return;
        var k = r.id;
        if (!hits[k] || hits[k].date > d) hits[k] = { rule: r, date: d, info: day, order: r._order || 0 };
      });
    }
    // 补上规则原始顺序，用于同优先级稳定
    var idxMap = {};
    rules.forEach(function (r, idx) { idxMap[r.id] = idx; });

    var base = new Date(from.getFullYear(), from.getMonth(), from.getDate());
    var candidates = [];
    Object.keys(hits).forEach(function (k) {
      var h = hits[k];
      var daysLeft = Math.round((h.date - base) / 86400000);
      var reminds = h.rule.remindDays === undefined ? [0] : (h.rule.remindDays || []);
      var hit = reminds.some(function (n) { return n === daysLeft; });
      if (!hit) return;
      candidates.push({
        rule: h.rule, targetDate: h.date, daysLeft: daysLeft, info: h.info,
        dup: h.rule.dup, override: !!h.rule._override,
        id: h.rule.id, _uid: h.rule.id + '@' + daysLeft,
        idx: idxMap[h.rule.id]
      });
    });
    candidates.sort(function (a, b) {
      if (a.daysLeft !== b.daysLeft) return a.daysLeft - b.daysLeft;
      return levelPri(a.rule) - levelPri(b.rule) || a.idx - b.idx;
    });
    /* 同一 dup 键同一天只保留一条：优先用户改过提醒配置者，其次重要度、定义次序 */
    var byKey = {};
    candidates.forEach(function (e) {
      var k = (e.dup || ('id:' + e.id)) + '#';
      var key = ymdOf(e.targetDate) + '|' + k;
      var score = (e.override ? 0 : 10) + levelPri(e.rule) + e.idx * 0.0001;
      if (!byKey[key] || score < byKey[key].score) byKey[key] = { e: e, score: score };
    });
    var kept = {};
    Object.keys(byKey).forEach(function (k) { kept[byKey[k].e._uid] = true; });
    return candidates.filter(function (e) { return kept[e._uid]; }).map(function (e) {
      return { rule: e.rule, targetDate: e.targetDate, daysLeft: e.daysLeft, info: e.info };
    });
  }

  /**
   * 列出未来若干天内命中的节日（不做提醒天数过滤，仅按日期排序）
   */
  function nextList(from, lookahead) {
    var rules = activeRules();
    var idxMap = {};
    rules.forEach(function (r, idx) { idxMap[r.id] = idx; });
    var out = [];
    var base = new Date(from.getFullYear(), from.getMonth(), from.getDate());
    for (var i = 0; i <= lookahead; i++) {
      var d = new Date(base.getFullYear(), base.getMonth(), base.getDate() + i);
      var day = global.Cal.info(d);
      rules.forEach(function (r) {
        if (!matchForSchedule(r, day)) return;
        out.push({ rule: r, targetDate: d, daysLeft: i, info: day,
                   dup: r.dup, override: !!r._override, _uid: r.id + '@' + i,
                   idx: idxMap[r.id] });
      });
    }
    out.sort(function (a, b) {
      if (a.daysLeft !== b.daysLeft) return a.daysLeft - b.daysLeft;
      return levelPri(a.rule) - levelPri(b.rule) || a.idx - b.idx;
    });
    var byKey = {};
    out.forEach(function (e) {
      var k = (e.dup || ('id:' + e.rule.id)) + '#';
      var key = ymdOf(e.targetDate) + '|' + k;
      var score = (e.override ? 0 : 10) + levelPri(e.rule) + e.idx * 0.0001;
      if (!byKey[key] || score < byKey[key].score) byKey[key] = { e: e, score: score };
    });
    var kept = {};
    Object.keys(byKey).forEach(function (k) { kept[byKey[k].e._uid] = true; });
    return out.filter(function (e) { return kept[e._uid]; }).map(function (e) {
      return { rule: e.rule, targetDate: e.targetDate, daysLeft: e.daysLeft, info: e.info };
    });
  }

  /* ---------- 规则文字说明 ---------- */

  function monthName(cal, m) {
    if (cal === 'tibetan') return TIB_MONTHS[m - 1] || (m + '月');
    return LUNAR_MONTHS[m - 1] || (m + '月');
  }

  function describe(rule) {
    var cal = rule.calendar || 'lunar';
    var pref = cal === 'tibetan' ? '藏历' : (cal === 'solar' ? '公历' : '农历');
    var when = '', schedule = '';

    if (cal === 'solar') {
      var WD = ['周日', '周一', '周二', '周三', '周四', '周五', '周六'];
      if (rule.nthWeekday) {
        when = rule.month + '月第' + rule.nthWeekday + '个' + WD[rule.weekday || 0];
        schedule = '公历 ' + rule.month + '月第' + rule.nthWeekday + '个' + WD[rule.weekday || 0];
      } else {
        when = rule.month + '月' + rule.day + '日';
        schedule = '公历 ' + rule.month + '月' + rule.day + '日';
      }
      return { when: when, schedule: schedule };
    }

    if (cal === 'jieqi') {
      schedule = '二十四节气 · ' + (rule.name || '');
      return { when: '二十四节气', schedule: schedule };
    }

    if (rule.allDays) {
      var ms = (rule.months || []).map(function (m) { return monthName(cal, m); }).join('、');
      when = ms + ' 整月';
      schedule = pref + ' ' + ms + ' 整月，每日皆可（提醒只在月初触发）';
      return { when: when, schedule: schedule };
    }

    if (rule.byMonth) {
      var keys = Object.keys(rule.byMonth).map(Number).sort(function (a, b) { return a - b; });
      var parts = keys.map(function (m) {
        var ds = rule.byMonth[m] || [];
        var last = '';
        if (rule.lastDayFallback && ds.indexOf(30) >= 0) last = '（小月廿九）';
        return monthName(cal, m) + ds.join('、') + '日' + last;
      });
      schedule = pref + '：' + parts.join('；');
      when = keys.length >= 6 ? '每月多日' : (keys.map(function (m) { return monthName(cal, m); }).join('、') + '多日');
      return { when: when, schedule: schedule };
    }

    if ((rule.month === 0 || rule.month === undefined || rule.everyMonth) && !rule.months) {
      var dl = rule.days && rule.days.length ? rule.days : (rule.day > 0 ? [rule.day] : []);
      if (rule.daysSmall && rule.daysSmall.length)
        schedule = pref + ' 每月 ' + dl.join('、') + ' 日（小月 ' + rule.daysSmall.join('、') + ' 日）';
      else
        schedule = pref + ' 每月 ' + dl.join('、') + ' 日';
      when = '每月 ' + dl.join('/') + ' 日';
      return { when: when, schedule: schedule };
    }

    if (rule.months && rule.months.length) {
      var mnames = rule.months.map(function (m) { return monthName(cal, m); }).join('、');
      var dlist = rule.days && rule.days.length ? rule.days : (rule.day > 0 ? [rule.day] : []);
      when = mnames + ' ' + dlist.join('/') + ' 日';
      schedule = pref + ' ' + mnames + ' 的 ' + dlist.join('、') + ' 日';
      return { when: when, schedule: schedule };
    }

    /* 单月单日（或单月多日） */
    var mo = rule.month;
    var days = rule.days && rule.days.length ? rule.days : (rule.day > 0 ? [rule.day] : []);
    var mname = mo ? monthName(cal, mo) : '';
    var dstr = mo ? days.join('、') : days.join('/');
    if (mo && days.length === 1) {
      var dd = days[0];
      var suffix = '';
      if (dd === 30 && rule.lastDayFallback) suffix = '（小月廿九）';
      when = (rule.leap === true ? '闰' : '') + mname + dd + '日' + suffix;
      schedule = pref + ' ' + (rule.leap === true ? '闰' : '') + mname + dd + '日' + suffix;
    } else if (mo) {
      when = mname + ' ' + dstr + ' 日';
      schedule = pref + ' ' + mname + ' 的 ' + dstr + ' 日';
    } else {
      when = '每月 ' + dstr + ' 日';
      schedule = pref + ' 每月 ' + dstr + ' 日';
    }
    return { when: when, schedule: schedule };
  }

  /* ---------- 预览（历法算术直取未来 4 次日期） ---------- */

  function pad2(n) { return n < 10 ? '0' + n : '' + n; }
  function ymdString(d) { return d.getFullYear() + '-' + pad2(d.getMonth() + 1) + '-' + pad2(d.getDate()); }

  function preview(rawRule, fromYmd) {
    var rule = rawRule;
    if (typeof rawRule === 'string') {
      try { rule = JSON.parse(rawRule); } catch (e) { return { dates: [] }; }
    }
    if (!rule || typeof rule !== 'object') return { dates: [] };

    var today;
    if (fromYmd && typeof fromYmd === 'string' && fromYmd) {
      var p = fromYmd.split('-').map(Number);
      today = new Date(p[0], p[1] - 1, p[2]);
    } else {
      var now = new Date();
      today = new Date(now.getFullYear(), now.getMonth(), now.getDate());
    }
    if (isNaN(today.getTime())) return { dates: [] };
    var t0 = today.getTime();
    var out = [];
    function addDate(d) {
      if (!d) return;
      var dd = new Date(d.getFullYear(), d.getMonth(), d.getDate());
      if (isNaN(dd.getTime()) || dd.getTime() < t0) return;
      for (var i = 0; i < out.length; i++) if (out[i].getTime() === dd.getTime()) return;
      out.push(dd);
    }

    var cal = rule.calendar === 'tibetan' ? 'tibetan'
            : (rule.calendar === 'jieqi' ? 'jieqi'
            : (rule.calendar === 'solar' ? 'solar' : 'lunar'));

    if (cal === 'solar') {
      var y0s = today.getFullYear();
      for (var ys = y0s; ys <= y0s + 6 && out.length < 4; ys++) {
        var sdate = null;
        if (rule.nthWeekday) {
          var wd = rule.weekday || 0;
          var first = new Date(ys, (rule.month || 1) - 1, 1);
          var offset = (wd - first.getDay() + 7) % 7;
          var dom = 1 + offset + (rule.nthWeekday - 1) * 7;
          var dim = new Date(ys, rule.month || 1, 0).getDate();
          if (dom <= dim) sdate = new Date(ys, (rule.month || 1) - 1, dom);
        } else if (rule.month >= 1 && rule.day >= 1) {
          sdate = new Date(ys, rule.month - 1, rule.day);
          if (sdate.getMonth() !== rule.month - 1) sdate = null;
        }
        addDate(sdate);
      }
    } else if (cal === 'jieqi') {
      var jqName = rule.name || rule.jieqi || '';
      if (!jqName || typeof Lunar === 'undefined' || !Lunar.fromYmd) return { dates: [] };
      var y0j = today.getFullYear();
      for (var yj = y0j - 1; yj <= y0j + 5; yj++) {
        try {
          var tb = Lunar.fromYmd(yj, 6, 1).getJieQiTable();
          var sj = tb[jqName];
          if (sj) addDate(new Date(sj.getYear(), sj.getMonth() - 1, sj.getDay()));
        } catch (e1) { /* 跳过越界年份 */ }
      }
    } else if (cal === 'lunar') {
      var info0 = global.Cal.info(today);
      var ly0 = info0.lunar ? info0.lunar.year : today.getFullYear();
      for (var yi = 0; yi < 6 && out.length < 4; yi++) {
        var ms;
        try { ms = LunarYear.fromYear(ly0 + yi).getMonths(); } catch (e2) { continue; }
        for (var mi = 0; mi < ms.length && out.length < 4; mi++) {
          var m = ms[mi];
          var mm = m.getMonth();
          var absM = Math.abs(mm);
          if (rule.months && rule.months.length) {
            if (!arrHas(rule.months, absM)) continue;
          } else if (rule.byMonth) {
            if (!rule.byMonth[absM]) continue;
          } else if (rule.month > 0 && !rule.everyMonth) {
            if (absM !== rule.month) continue;
          }
          if (rule.leap === true && mm > 0) continue;
          var dc = m.getDayCount();
          var days;
          if (rule.allDays) days = [1];
          else if (rule.byMonth) days = rule.byMonth[absM];
          else if (rule.daysSmall && dc === 29) days = rule.daysSmall;
          else if (rule.days && rule.days.length) days = rule.days;
          else if (rule.day > 0) days = [rule.day];
          else days = null;
          if (!days) continue;
          for (var di = 0; di < days.length && out.length < 4; di++) {
            var day = days[di];
            if (day > dc) {
              if (day === 30 && dc === 29 && rule.lastDayFallback) day = 29;
              else continue;
            }
            if (day < 1) continue;
            var sd = Solar.fromJulianDay(m.getFirstJulianDay() + day - 1);
            addDate(new Date(sd.getYear(), sd.getMonth() - 1, sd.getDay()));
          }
        }
      }
    } else {
      var ti0 = global.Cal.info(today).tibetan;
      var ty0 = ti0 ? ti0.year : 0;
      var months = [];
      if (rule.byMonth) {
        months = Object.keys(rule.byMonth).map(Number).sort(function (a, b) { return a - b; });
      } else if (rule.months && rule.months.length) {
        months = rule.months.slice().sort(function (a, b) { return a - b; });
      } else if (!(rule.month > 0) || rule.everyMonth) {
        for (var q = 1; q <= 12; q++) months.push(q);
      } else {
        months.push(rule.month);
      }
      var wants = (rule.leap === true) ? [true] : (rule.leap === false ? [false] : [false, true]);
      var wild = (rule.everyMonth || !(rule.month > 0));
      function tibMatches(y, mo, dd, wl, arr) {
        if (typeof Tibetan.matchesInYear === 'function') {
          var hits = Tibetan.matchesInYear(y, mo, dd, wl);
          for (var k = 0; k < hits.length; k++)
            arr.push(new Date(hits[k].getFullYear(), hits[k].getMonth(), hits[k].getDate()).getTime());
        } else if (typeof Tibetan.toSolar === 'function') {
          var g = Tibetan.toSolar(y, mo, dd, wl, undefined);
          if (g) arr.push(new Date(g.getFullYear(), g.getMonth(), g.getDate()).getTime());
        }
      }
      function tibAdd(y, mo, dd) {
        var hits = [];
        if (wild) tibMatches(y, mo, dd, undefined, hits);
        else for (var w = 0; w < wants.length; w++) tibMatches(y, mo, dd, wants[w], hits);
        hits.sort(function (a, b) { return a - b; });
        for (var k = 0; k < hits.length; k++) addDate(new Date(hits[k]));
      }
      for (var yt = ty0; yt <= ty0 + 4 && out.length < 4; yt++) {
        for (var mo_i = 0; mo_i < months.length && out.length < 4; mo_i++) {
          var mo = months[mo_i];
          var tdays;
          if (rule.byMonth && rule.byMonth[mo]) tdays = rule.byMonth[mo];
          else if (rule.days && rule.days.length) tdays = rule.days;
          else if (rule.day > 0) tdays = [rule.day];
          else tdays = [];
          for (var tdi = 0; tdi < tdays.length && out.length < 4; tdi++) {
            var tdd = tdays[tdi];
            var before = out.length;
            tibAdd(yt, mo, tdd);
            if (out.length === before && rule.lastDayFallback)
              tibAdd(yt, mo, Math.max(1, tdd - 1));
          }
        }
      }
    }

    out.sort(function (a, b) { return a - b; });
    var dates = out.slice(0, 4).map(function (d) {
      return { date: ymdString(d), daysLeft: Math.round((d.getTime() - t0) / 86400000) };
    });
    return { dates: dates };
  }

  /** 某节气在节气配置里是否启用（内置管理里停用后不再显示） */
  function jieqiVisible(name) {
    if (!name) return false;
    for (var i = 0; i < BUILTIN.length; i++) {
      var b = BUILTIN[i];
      if (b.calendar === 'jieqi' && b.name === name) return !isDisabled(b.id);
    }
    return true;
  }

  /** 内置节日 + 已存覆盖 + 临时 patch 的有效规则（给预览/弹窗用） */
  function builtinEffective(id, patch) {
    var base = null;
    for (var i = 0; i < BUILTIN.length; i++) {
      if (BUILTIN[i].id === id) { base = BUILTIN[i]; break; }
    }
    if (!base) return null;
    var ov = remindCache[id] || {};
    var eff = Object.assign({}, base, ov);
    if (patch && typeof patch === 'object') eff = Object.assign(eff, patch);
    eff.custom = false;
    return eff;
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
    clearBuiltinRemind: clearBuiltinRemind,
    describe: describe,
    preview: preview,
    jieqiVisible: jieqiVisible,
    builtinEffective: builtinEffective,
    monthName: monthName,
    LUNAR_MONTHS: LUNAR_MONTHS,
    TIB_MONTHS: TIB_MONTHS
  };
})(typeof window !== 'undefined' ? window : globalThis);
