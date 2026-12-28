#!/usr/bin/env bash
# check-release.sh —— 核对 GitHub 仓库与 README 链接的一致性
#
# 为什么需要这个脚本：
#   发版后最容易出错的地方不是代码，而是「README 里写的」和「GitHub 上实际的」
#   对不上。文件名差一个中英文、标签打错、附件忘了传，都会让下载链接变成 404，
#   而页面上看起来一切正常 —— 不点进去根本发现不了。
#
# 用法：
#   ./check-release.sh              # 检查默认仓库的 latest release
#   ./check-release.sh v1.1.0       # 检查指定标签
#
# 依赖：curl、python3（解析 JSON）。不需要 token，公开仓库的只读 API 免认证。

set -uo pipefail
cd "$(dirname "$0")"

REPO="Ramble-sudo/luntib"
TAG="${1:-}"
API="https://api.github.com/repos/$REPO"

pass=0; fail=0; warn=0
ok()   { printf '  \033[32m✓\033[0m %s\n' "$*"; pass=$((pass+1)); }
bad()  { printf '  \033[31m✗\033[0m %s\n' "$*"; fail=$((fail+1)); }
note() { printf '  \033[33m!\033[0m %s\n' "$*"; warn=$((warn+1)); }

echo
echo "===== 1. 仓库基本信息 ====="
info=$(curl -s --max-time 20 "$API")
if echo "$info" | grep -q '"full_name"'; then
    ok "仓库可访问：$REPO"
    echo "$info" | python3 -c "
import json,sys
d=json.load(sys.stdin)
print('     默认分支:', d.get('default_branch'))
print('     可见性  :', d.get('visibility'))
print('     描述    :', d.get('description') or '(空)')
"
else
    bad "仓库 API 无响应或仓库不存在"
    echo "     检查网络代理，或确认仓库名是否正确"
    exit 1
fi

echo
echo "===== 2. 分支与标签 ====="
# 有些环境下系统 ssh_config.d 里的文件属主异常（如 nobody:nobody），
# ssh 直接拒绝运行，报 "Bad owner or permissions"。这不是仓库的问题，
# 但会让 fetch 失败、把「本地与远程不一致」误报出来。用一份最小配置绕开。
# 密钥路径不写死，优先取 LUNTIB_SSH_KEY，否则自动探测 ~/.ssh 下的常用私钥。
SSH_ALT=""
if ! ssh -o ConnectTimeout=5 -T git@github.com >/dev/null 2>&1; then
    _cfg=$(mktemp)
    _key="${LUNTIB_SSH_KEY:-$(ls ~/.ssh/id_ed25519* ~/.ssh/id_rsa 2>/dev/null | head -n1)}"
    {
        printf 'Host github.com\n  User git\n  IdentitiesOnly yes\n  StrictHostKeyChecking accept-new\n'
        [ -n "$_key" ] && printf '  IdentityFile %s\n' "$_key"
    } > "$_cfg"
    chmod 600 "$_cfg"
    SSH_ALT="-i $_cfg"
fi

if git rev-parse --git-dir >/dev/null 2>&1; then
    if GIT_SSH_COMMAND="ssh ${SSH_ALT:+-F ${SSH_ALT#-i }}" git fetch --quiet origin 2>/dev/null; then
        local_head=$(git rev-parse HEAD 2>/dev/null)
        remote_head=$(git rev-parse origin/main 2>/dev/null)
        if [ -n "$local_head" ] && [ "$local_head" = "$remote_head" ]; then
            ok "本地与远程 main 一致（${local_head:0:7}）"
        else
            bad "本地与远程不一致：本地 ${local_head:0:7} / 远程 ${remote_head:0:7}"
            echo "     本地有未推送的提交，或远程有新提交"
        fi
    else
        note "git fetch 失败，跳过分支比对（不影响下载链接核对）"
    fi
    if [ -n "$(git status --porcelain)" ]; then
        note "工作区有未提交改动"
    else
        ok "工作区干净"
    fi
else
    note "不是 git 仓库，跳过分支比对"
fi

# 标签是否存在
if [ -n "$TAG" ]; then
    if curl -s --max-time 20 "$API/git/ref/tags/$TAG" | grep -q '"ref"'; then
        ok "标签 $TAG 存在"
    else
        bad "标签 $TAG 不存在 —— Release 必须关联到真实标签"
    fi
fi

echo
echo "===== 3. Release 与附件 ====="
if [ -n "$TAG" ]; then
    rel_url="$API/releases/tags/$TAG"
else
    rel_url="$API/releases/latest"
fi
rel=$(curl -s --max-time 20 "$rel_url")
if echo "$rel" | grep -q '"tag_name"'; then
    echo "$rel" | python3 -c "
import json,sys
d=json.load(sys.stdin)
print('     标签  :', d.get('tag_name'))
print('     标题  :', d.get('name'))
print('     附件数:', len(d.get('assets',[])))
" | sed 's/^/  /'
    ok "Release 存在"

    # 把远程附件名与大小导出，供后面比对
    assets=$(echo "$rel" | python3 -c "
import json,sys
d=json.load(sys.stdin)
for a in d.get('assets',[]):
    print(f\"{a['name']}\t{a['size']}\")
")
else
    bad "找不到 Release（$rel_url）"
    echo "     仓库有标签但没有 Release 时，下载链接全部 404"
    assets=""
fi

echo
echo "===== 4. README 里的下载链接是否指向真实附件 ====="
# 从 README 抓所有 releases/download 直链，提取文件名，逐条比对
if [ -n "$assets" ]; then
    links=$(grep -oE "https://github\.com/$REPO/releases/download/[^ )\`\"]+" README.md 2>/dev/null | sort -u)
    if [ -z "$links" ]; then
        note "README 里没有 releases/download 直链"
    else
        while IFS= read -r url; do
            [ -n "$url" ] || continue
            # 取 URL 末段并做 URL 解码（中文名会编码成 %E8...）
            fname=$(basename "$url")
            decoded=$(python3 -c "
import sys,urllib.parse
print(urllib.parse.unquote(sys.argv[1]))
" "$fname")
            if echo "$assets" | cut -f1 | grep -qxF "$decoded"; then
                sz=$(echo "$assets" | awk -F'\t' -v n="$decoded" '$1==n{print $2}')
                ok "链接有效：$decoded（$(( sz / 1024 / 1024 )) MB）"
            else
                bad "链接指向不存在的附件：$decoded"
                echo "     远程实际有的："
                echo "$assets" | cut -f1 | sed 's/^/       - /'
            fi
        done <<< "$links"
    fi
fi

echo
echo "===== 5. 体积标注是否与实际相符 ====="
if [ -n "$assets" ]; then
    while IFS=$'\t' read -r name size; do
        [ -n "$name" ] || continue
        # 用四舍五入而不是截断：29133304 字节 = 27.79 MiB，标注 28 MB 是对的，
        # 但整数除法会算成 27，导致假阳性。fmt 保留一位小数也一并给出。
        mb=$(python3 -c "print(round($size / 1024 / 1024))")
        mb1=$(python3 -c "print(f'{$size / 1024 / 1024:.1f}')")
        # 在 README 表格里找该文件名所在行，提取标注的体积
        claimed=$(grep -F "$name" README.md | grep -oE '[0-9]+ ?MB' | head -1 | grep -oE '[0-9]+')
        if [ -z "$claimed" ]; then
            note "$name：README 未标注体积（实际 ${mb1} MB）"
        elif [ "$claimed" -eq "$mb" ]; then
            ok "$name：标注 ${claimed} MB，实际 ${mb1} MB"
        else
            bad "$name：标注 ${claimed} MB，实际 ${mb1} MB"
        fi
    done <<< "$assets"
fi

echo
echo "===== 6. 其他链接可达性 ====="
# 本地相对链接（图片、LICENSE）只检查文件是否存在，比发 HTTP 请求可靠
for f in $(grep -oE '\]\([^)h][^)]*\)' README.md 2>/dev/null | sed 's/^](//;s/)$//' | sort -u); do
    # 跳过锚点与已处理的 releases 链接
    case "$f" in \#*) continue;; http*) continue;; esac
    if [ -e "$f" ]; then
        ok "本地文件存在：$f"
    else
        bad "本地文件缺失：$f"
    fi
done

echo
echo "===== 结果 ====="
printf '  通过 %d 项，警告 %d 项，失败 %d 项\n' "$pass" "$warn" "$fail"
if [ "$fail" -eq 0 ]; then
    printf '  \033[32m全部通过\033[0m\n'
    exit 0
else
    printf '  \033[31m有 %d 项失败，需要修复\033[0m\n' "$fail"
    exit 1
fi
