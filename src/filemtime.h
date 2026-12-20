/* filemtime.h —— 文件修改时间（微秒）查询的小工具
 *
 * 配置文件的 mtime 检测是刷新链路里最频繁的操作（浮窗 30 秒一刷、
 * 主窗口点日期、各对话框打开都会查）。原来每个模块都用 GFile +
 * g_file_query_info，要建 GFile、GFileInfo 两个 GObject，开销不小。
 * 这里统一改用 g_stat（GLib 对 stat 的封装，跨 libc 安全），只做一次
 * 系统调用 + 一个栈上结构体，各模块共用一份实现。
 *
 * 字段名差异（glibc 的 st_mtim vs macOS/BSD 的 st_mtimespec）在这里用
 * 平台宏收口，其余代码不必关心。
 */
#ifndef LUNTIB_FILEMTIME_H
#define LUNTIB_FILEMTIME_H

#include <glib.h>
#include <glib/gstdio.h>

static inline gint64 luntib_file_mtime(const char *path) {
    if (!path || !path[0]) return 0;
    GStatBuf st;
    if (g_stat(path, &st) != 0) return 0;
#if defined(__APPLE__)
    gint64 sec = (gint64)st.st_mtimespec.tv_sec;
    gint64 nsec = (gint64)st.st_mtimespec.tv_nsec;
#else
    gint64 sec = (gint64)st.st_mtim.tv_sec;
    gint64 nsec = (gint64)st.st_mtim.tv_nsec;
#endif
    return sec * G_USEC_PER_SEC + nsec / 1000;
}

#endif /* LUNTIB_FILEMTIME_H */
