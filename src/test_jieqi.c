/* test_jieqi.c —— 二十四节气独立配置测试 */
#include "jieqi.h"
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("  ✓ %s\n", msg); \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

int main(void) {
    printf("\n[1] 二十四节气配置（jieqi.json）\n");
    gchar *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    gchar *path = g_build_filename(dir, "test-jieqi.json", NULL);
    g_free(dir);
    g_unlink(path);

    JieqiModel *m = jieqi_new(path);
    const JieqiCfg *c = jieqi_get(m);
    CHECK(c && c->show && !c->remind && strcmp(c->remind_time, "08:00") == 0 &&
          c->color[0] == 0, "默认：显示开、提醒关、08:00、沿用默认绿");

    JieqiCfg want;
    memset(&want, 0, sizeof(want));
    want.show = FALSE;
    want.remind = TRUE;
    snprintf(want.remind_time, sizeof(want.remind_time), "17:30");
    snprintf(want.color, sizeof(want.color), "#123456");
    jieqi_set(m, &want);
    c = jieqi_get(m);
    CHECK(!c->show && c->remind && strcmp(c->remind_time, "17:30") == 0 &&
          strcmp(c->color, "#123456") == 0, "设置后立即读回一致");

    /* 另一个模型实例从磁盘读回，确认已落盘 */
    JieqiModel *m2 = jieqi_new(path);
    const JieqiCfg *c2 = jieqi_get(m2);
    CHECK(!c2->show && c2->remind && strcmp(c2->color, "#123456") == 0,
          "配置已落盘，新实例读回一致");
    jieqi_free(m2);

    g_file_set_contents(path,
        "{\"show\":true,\"remind\":false,\"remindTime\":\"09:05\",\"color\":\"\"}\n",
        -1, NULL);
    c = jieqi_get(m);
    CHECK(c->show && !c->remind && strcmp(c->remind_time, "09:05") == 0 &&
          c->color[0] == 0, "外部修改文件后 mtime 检测生效");

    JieqiCfg bad = want;
    snprintf(bad.remind_time, sizeof(bad.remind_time), "99:99");
    snprintf(bad.color, sizeof(bad.color), "red;evil");
    jieqi_set(m, &bad);
    c = jieqi_get(m);
    CHECK(strcmp(c->remind_time, "08:00") == 0 && c->color[0] == 0,
          "非法时刻/颜色回退默认值");

    CHECK(jieqi_valid_color("") && jieqi_valid_color("#abcdef") &&
          !jieqi_valid_color("aabbcc") && !jieqi_valid_color("#abcd"),
          "颜色校验只认空串或 #RRGGBB");
    CHECK(jieqi_valid_time("00:00") && jieqi_valid_time("23:59") &&
          !jieqi_valid_time("24:00") && !jieqi_valid_time("8:00"),
          "时刻校验只认 HH:MM");

    jieqi_reset(m);
    c = jieqi_get(m);
    CHECK(c->show && !c->remind && strcmp(c->remind_time, "08:00") == 0 &&
          c->color[0] == 0, "恢复默认生效");

    jieqi_free(m);
    g_unlink(path);
    g_free(path);
    printf("\n%s (失败 %d 项)\n\n", g_fail ? "有测试未通过" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
