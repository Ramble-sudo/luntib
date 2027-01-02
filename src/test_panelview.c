/* test_panelview.c —— XFCE Panel 插件显示配置测试 */
#include "panelview.h"
#include "feststyle.h"
#include "iconstyle.h"
#include "filemtime.h"
#include <glib/gstdio.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("  ✓ %s\n", msg); \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

int main(void) {
    printf("\n[1] Panel 插件配置（panelview.json）\n");
    gchar *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    gchar *path = g_build_filename(dir, "test-panelview.json", NULL);
    g_free(dir);
    g_unlink(path);

    PanelViewModel *pv = panelview_new(path);
    const PanelViewCfg *c = panelview_get(pv);
    CHECK(c != NULL, "模型创建成功");
    CHECK(c && c->show[PANELVIEW_SOLAR] && c->show[PANELVIEW_LUNAR] &&
          c->show[PANELVIEW_TIBETAN] && c->show[PANELVIEW_JIEQI] &&
          c->show[PANELVIEW_QUOTE], "默认勾选公历/农历/藏历/节气/提示语");
    CHECK(c && c->scroll && c->pause_hover && !c->always_scroll &&
          c->interval_ms == 60 && c->click_action == 0 && c->font_size == 0,
          "默认滚动、间隔 60ms、自动字号、点击开主界面");
    CHECK(c && c->step_px == 2 && c->marquee_speed == 4,
          "默认替换速度 2、走马灯速度 4px/帧");
    CHECK(c && c->lines == 1 && c->animate, "默认单行独立标签且平滑切换");
    CHECK(c && c->box_width == 0 && c->show_icon,
          "默认显示框长度自动适配、开启类别小图标");
    {
        int ok = 1;
        for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
            if (c->order[i] != i || !c->item_icon[i]) ok = 0;
        CHECK(ok, "默认 order 为 0..16 完整排列，默认逐项小图标全开");
    }

    printf("\n[2] 组件元数据\n");
    int groups[3] = { 0, 0, 0 };
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++) {
        char m[128];
        snprintf(m, sizeof(m), "组件 %d (%s) id/名称/类别自洽",
                 i, panelview_item_id(i));
        CHECK(panelview_item_id(i)[0] && panelview_item_name(i)[0] &&
              panelview_item_from_id(panelview_item_id(i)) == i &&
              panelview_item_festkind(i) >= 0 &&
              panelview_item_festkind(i) < FESTK_COUNT, m);
        int g = panelview_item_group(i);
        if (g >= 0 && g < 3) groups[g]++;
    }
    CHECK(groups[0] == 3 && groups[1] == 9 && groups[2] == 5,
          "分组 3 日期 + 9 节日 + 5 其他（含公历节日与假期）");
    CHECK(panelview_item_from_id("not-exist") == -1, "未知 id 返回 -1");

    printf("\n[2b] 待办三项各有专属圆形徽记与用途说明\n");
    CHECK(panelview_item_iconkind(PANELVIEW_TODO) == FESTK_TODO_DAILY &&
          panelview_item_iconkind(PANELVIEW_TODO_COUNT) == ICONK_TODO_COUNT &&
          panelview_item_iconkind(PANELVIEW_TODO_DUE) == ICONK_TODO_DUE,
          "今日待办事项/待办数量/待办期限分别用对勾/清单计数/时钟徽记");
    CHECK(panelview_item_iconkind(-1) == FESTK_COUNT &&
          panelview_item_iconkind(PANELVIEW_ITEM_COUNT) == FESTK_COUNT,
          "越界组件图标类别回退 FESTK_COUNT");
    CHECK(panelview_item_festkind(PANELVIEW_TODO_COUNT) == FESTK_TODO_DAILY &&
          panelview_item_festkind(PANELVIEW_TODO_DUE) == FESTK_TODO_DAILY,
          "三项待办的文字颜色仍统一取单日待办类别色");
    CHECK(panelview_item_tip(PANELVIEW_TODO) &&
          strstr(panelview_item_tip(PANELVIEW_TODO), "标题") &&
          panelview_item_tip(PANELVIEW_TODO_COUNT) &&
          panelview_item_tip(PANELVIEW_TODO_DUE) &&
          strstr(panelview_item_tip(PANELVIEW_TODO_DUE), "标题：期限") &&
          !panelview_item_tip(PANELVIEW_SOLAR),
          "三项待办有用途说明（期限按标题：期限成对），其他项不强行加说明");
    CHECK(strcmp(panelview_item_name(PANELVIEW_TODO), "今日待办事项") == 0 &&
          strcmp(panelview_item_name(PANELVIEW_TODO_DUE), "待办期限") == 0 &&
          strcmp(panelview_item_id(PANELVIEW_TODO_DUE), "todo_due") == 0,
          "命名统一为「今日待办事项 / 待办期限」，配置 id 保持兼容");

    printf("\n[2c] 备忘录显示项（v1.12.9）\n");
    CHECK(strcmp(panelview_item_id(PANELVIEW_MEMO), "memo") == 0 &&
          strcmp(panelview_item_name(PANELVIEW_MEMO), "备忘录") == 0 &&
          panelview_item_group(PANELVIEW_MEMO) == 2 &&
          panelview_item_from_id("memo") == PANELVIEW_MEMO,
          "备忘录 id/名称/分组自洽，且可从 id 反查");
    CHECK(panelview_item_iconkind(PANELVIEW_MEMO) == ICONK_MEMO &&
          panelview_item_festkind(PANELVIEW_MEMO) == FESTK_QUOTE,
          "备忘录用便签徽记，文字色沿用提示语类别色（不新增字体色类别）");
    CHECK(!c->show[PANELVIEW_MEMO] &&
          panelview_item_tip(PANELVIEW_MEMO) &&
          strstr(panelview_item_tip(PANELVIEW_MEMO), "最近改动"),
          "备忘录默认不勾选避免老配置突变，并带用途说明");

    printf("\n[3] 设置 / 落盘 / 外部修改\n");
    PanelViewCfg want = *c;
    want.show[PANELVIEW_QUOTE] = 0;
    want.show[PANELVIEW_TODO_DUE] = 1;
    want.interval_ms = 120;
    want.step_px = 3;
    want.marquee_speed = 12;
    want.font_size = 14;
    want.click_action = 1;
    want.lines = 2;
    want.animate = FALSE;
    want.box_width = 60;
    want.show_icon = FALSE;
    want.item_icon[PANELVIEW_QUOTE] = 0;
    CHECK(panelview_cfg_move(&want, PANELVIEW_LUNAR, -1), "把农历标签上移一位");
    CHECK(want.order[0] == PANELVIEW_LUNAR && want.order[1] == PANELVIEW_SOLAR,
          "order 交换结果正确");
    snprintf(want.sep, sizeof(want.sep), " | ");
    snprintf(want.color, sizeof(want.color), "#AABBCC");
    panelview_set(pv, &want);
    c = panelview_get(pv);
    CHECK(!c->show[PANELVIEW_QUOTE] && c->show[PANELVIEW_TODO_DUE] &&
          c->interval_ms == 120 && c->step_px == 3 && c->marquee_speed == 12 &&
          c->font_size == 14 && c->click_action == 1 &&
          strcmp(c->color, "#AABBCC") == 0,
          "设置后立即读回一致");
    CHECK(c->lines == 2 && !c->animate && c->box_width == 60 && !c->show_icon &&
          !c->item_icon[PANELVIEW_QUOTE] && c->item_icon[PANELVIEW_SOLAR] &&
          c->order[0] == PANELVIEW_LUNAR && c->order[1] == PANELVIEW_SOLAR,
          "行数/动画/显示框长度(60px)/逐项小图标/顺序立即读回一致");

    PanelViewModel *pv2 = panelview_new(path);
    const PanelViewCfg *c2 = panelview_get(pv2);
    CHECK(!c2->show[PANELVIEW_QUOTE] && c2->click_action == 1 &&
          c2->marquee_speed == 12 &&
          strcmp(c2->color, "#AABBCC") == 0 && strcmp(c2->sep, " | ") == 0,
          "已落盘，新实例读回一致（含走马灯速度）");
    CHECK(c2->lines == 2 && !c2->animate && c2->box_width == 60 &&
          !c2->show_icon && !c2->item_icon[PANELVIEW_QUOTE] &&
          c2->item_icon[PANELVIEW_SOLAR] && c2->order[0] == PANELVIEW_LUNAR &&
          c2->order[1] == PANELVIEW_SOLAR, "行数/动画/显示框长度/逐项小图标/顺序已落盘");
    panelview_free(pv2);

    g_file_set_contents(path,
        "{\"show\":{\"solar\":0,\"lunar\":1},\"sep\":\" · \","
        "\"scroll\":false,\"interval_ms\":9999,\"font_size\":3,"
        "\"click_action\":9,\"color\":\"not-a-color\"}\n", -1, NULL);
    CHECK(panelview_reload_if_changed(pv), "外部修改触发 mtime 重载");
    c = panelview_get(pv);
    CHECK(!c->show[PANELVIEW_SOLAR] && c->show[PANELVIEW_LUNAR] &&
          !c->scroll && strcmp(c->sep, " · ") == 0,
          "外部内容读入正确");
    CHECK(c->interval_ms == 60 && c->font_size == 0 && c->click_action == 0 &&
          c->marquee_speed == 4 && c->color[0] == 0,
          "越界数值与非法颜色回退默认");
    CHECK(!panelview_reload_if_changed(pv), "未改动时不重复重载");

    /* 模拟低精度 mtime 文件系统（如 overlayfs 秒级粒度）：外部改写内容后
     * 把 mtime 强行恢复为旧值，仅凭内容比对也必须检测到变化。 */
    gint64 old_mtime = luntib_file_mtime(path);
    g_file_set_contents(path, "{\"show\":{\"tibetan\":0},\"scroll\":false}\n", -1, NULL);
    struct timespec ts[2] = {
        { .tv_sec = (time_t)(old_mtime / G_USEC_PER_SEC),
          .tv_nsec = (long)((old_mtime % G_USEC_PER_SEC) * 1000) },
        { .tv_sec = (time_t)(old_mtime / G_USEC_PER_SEC),
          .tv_nsec = (long)((old_mtime % G_USEC_PER_SEC) * 1000) }
    };
    utimensat(AT_FDCWD, path, ts, 0);
    CHECK(luntib_file_mtime(path) == old_mtime, "已伪造 mtime 不变");
    CHECK(panelview_reload_if_changed(pv), "mtime 不变但内容变化仍能触发重载");
    c = panelview_get(pv);
    CHECK(!c->show[PANELVIEW_TIBETAN] && !c->scroll, "内容变化已读入");
    CHECK(!panelview_reload_if_changed(pv), "重载后不再重复触发");

    printf("\n[3b] 走马灯速度支持亚像素慢速（0.1~20，v1.11.6）\n");
    {
        PanelViewCfg slow = *panelview_get(pv);
        slow.marquee_speed = 0.3;
        panelview_set(pv, &slow);
        CHECK(panelview_get(pv)->marquee_speed > 0.29 &&
              panelview_get(pv)->marquee_speed < 0.31,
              "走马灯速度可设为 0.3 px/帧（比旧的 1 px/帧更慢）");
        PanelViewModel *pv3 = panelview_new(path);
        CHECK(panelview_get(pv3)->marquee_speed > 0.29 &&
              panelview_get(pv3)->marquee_speed < 0.31,
              "亚像素走马灯速度正确落盘与回读");
        panelview_free(pv3);
        slow.marquee_speed = 0.05;
        panelview_set(pv, &slow);
        CHECK(panelview_get(pv)->marquee_speed == 4,
              "低于 0.1 的非法速度回退默认 4");
    }

    printf("\n[4] 恢复默认与颜色校验\n");
    panelview_reset(pv);
    c = panelview_get(pv);
    CHECK(c->show[PANELVIEW_SOLAR] && c->scroll && c->interval_ms == 60,
          "恢复默认生效");
    CHECK(panelview_valid_color("#123abc") && panelview_valid_color("#FFF000") &&
          !panelview_valid_color("red") && !panelview_valid_color("#12345") &&
          !panelview_valid_color("#GGGGGG"), "颜色校验只认 #RRGGBB");

    printf("\n[5] 独立标签顺序边界与非法值防护\n");
    PanelViewCfg mv = *c;
    gboolean r1 = panelview_cfg_move(&mv, PANELVIEW_SOLAR, -1);
    gboolean r2 = panelview_cfg_move(&mv, PANELVIEW_MEMO, +1);
    CHECK(!r1 && !r2, "首项上移 / 末项下移均被拒绝");
    gboolean r3 = panelview_cfg_move(&mv, -1, 1);
    gboolean r4 = panelview_cfg_move(&mv, PANELVIEW_ITEM_COUNT, -1);
    CHECK(!r3 && !r4, "越界 item 下标被拒绝");
    gboolean r5 = panelview_cfg_move(&mv, PANELVIEW_TIBETAN, +1);
    CHECK(r5 && mv.order[2] == PANELVIEW_FEST_LUNAR &&
          mv.order[3] == PANELVIEW_TIBETAN, "合法区间内下移一位生效");
    gboolean r6 = panelview_cfg_move(&mv, PANELVIEW_TIBETAN, -1);
    CHECK(r6 && memcmp(mv.order, c->order, sizeof(mv.order)) == 0,
          "反向移动可回到原顺序");

    mv.lines = 9;
    mv.box_width = 10;           /* 低于最小长度 20 */
    mv.order[3] = mv.order[2];   /* 破坏排列唯一性 */
    panelview_set(pv, &mv);
    c = panelview_get(pv);
    CHECK(c->lines == 1 && c->box_width == 0 &&
          c->order[0] == 0 && c->order[15] == 15,
          "越界行数/显示框长度与重复 order 回退默认");

    g_file_set_contents(path,
        "{\"lines\":7,\"animate\":true,"
        "\"order\":[\"solar\",\"lunar\",\"solar\"]}\n", -1, NULL);
    CHECK(panelview_reload_if_changed(pv), "外部写入非法 lines / order 触发重载");
    c = panelview_get(pv);
    CHECK(c->lines == 1 && c->order[0] == 0 && c->order[15] == 15,
          "外部文件里非法 lines / 短 order 被安全忽略");
    CHECK(c->order[16] == 16, "旧版较短 order 文件自动补齐为完整 17 项排列");

    panelview_free(pv);
    g_unlink(path);
    printf("\n%s（失败 %d 项）\n", g_fail ? "有测试未通过" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
