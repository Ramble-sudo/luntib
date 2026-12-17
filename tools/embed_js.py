#!/usr/bin/env python3
r"""把历法 JS 源文件转成 C 头文件里的字符串常量，编译进二进制。
这样托盘程序自包含，运行时不依赖网页项目目录。

关键点：
- 非 ASCII 字节用固定 3 位八进制转义（避免 \xNN 吞掉后续十六进制字符）
- 按 token 打包成行，确保转义序列不被切断
用法: python3 tools/embed_js.py [输出头文件] [源项目根目录]
默认输出 src/embedded_js.h，源项目为同级目录 ../luntib-web（兼容旧名 ../lunar-tibetan-cal）
"""
import os
import sys

FILES = [
    ("JS_LUNAR",         "vendor/lunar.js"),
    ("JS_TIBETAN_DATA",  "vendor/tibetan-data.js"),
    ("JS_TIBETAN",       "js/tibetan.js"),
    ("JS_CALENDAR_CORE", "js/calendar-core.js"),
    ("JS_FESTIVALS",     "js/festivals.js"),
]


def escape_tokens(data: bytes):
    """把字节流转成一个个 C 字符串 token（每个 token 是不可再分的转义或字符）。"""
    tokens = []
    for byte in data:
        if byte == 0x5C:        # backslash
            tokens.append("\\\\")
        elif byte == 0x22:      # double quote
            tokens.append('\\"')
        elif byte == 0x0A:
            tokens.append("\\n")
        elif byte == 0x0D:
            tokens.append("\\r")
        elif byte == 0x09:
            tokens.append("\\t")
        elif 0x20 <= byte < 0x7F:
            # '?' 需转义，避免与相邻 '?' 组成 trigraph（??= 等）
            tokens.append("\\077" if byte == 0x3F else chr(byte))
        else:
            # 固定 3 位八进制，不会像 \xNN 那样吞掉后面的字符
            tokens.append("\\%03o" % byte)
    return tokens


def pack_lines(tokens, width):
    """按 token 打包成若干行，保证不切断转义序列。"""
    lines, cur, length = [], [], 0
    for t in tokens:
        if length + len(t) > width and cur:
            lines.append("".join(cur))
            cur, length = [], 0
        cur.append(t)
        length += len(t)
    if cur:
        lines.append("".join(cur))
    return lines


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.dirname(here)
    default_out = os.path.join(root, "src", "embedded_js.h")
    # 网页版目录 1.2.0 起更名 luntib-web；仍兼容旧检出里的 lunar-tibetan-cal。
    parent = os.path.dirname(root)
    default_src = os.path.join(parent, "luntib-web")
    if not os.path.isdir(default_src):
        default_src = os.path.join(parent, "lunar-tibetan-cal")

    out_path = sys.argv[1] if len(sys.argv) > 1 else default_out
    src_root = (sys.argv[2] if len(sys.argv) > 2 else default_src).rstrip("/")

    if not os.path.isdir(src_root):
        print("找不到源项目目录: %s" % src_root, file=sys.stderr)
        print("用法: %s [输出头文件] [源项目根目录]" % sys.argv[0], file=sys.stderr)
        sys.exit(1)

    missing = [rel for _, rel in FILES
               if not os.path.isfile(os.path.join(src_root, rel))]
    if missing:
        print("源项目缺少文件: %s" % ", ".join(missing), file=sys.stderr)
        sys.exit(1)

    with open(out_path, "w", encoding="utf-8") as f:
        f.write("/* 由 tools/embed_js.py 自动生成，请勿手动编辑 */\n")
        f.write("#ifndef EMBEDDED_JS_H\n#define EMBEDDED_JS_H\n\n")
        for name, rel in FILES:
            with open(os.path.join(src_root, rel), "rb") as sf:
                data = sf.read()
            lines = pack_lines(escape_tokens(data), width=400)
            f.write("static const char %s[] =\n" % name)
            for i, line in enumerate(lines):
                tail = ";" if i == len(lines) - 1 else ""
                f.write('  "%s"%s\n' % (line, tail))
            f.write("\n")
        f.write("#endif\n")

    print("已生成 %s（%d 字节）" % (out_path, os.path.getsize(out_path)))


if __name__ == "__main__":
    main()
