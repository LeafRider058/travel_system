#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# 服务器存储一键部署（在本地仓库根目录执行，通过 SSH 推到远端主机）
#
#   ./server/deploy.sh                      # 用默认主机 47.93.87.66
#   SSH_HOST=1.2.3.4 ./server/deploy.sh     # 换一台机器
#   ./server/deploy.sh --no-restart         # 只同步文件，不重启服务
#
# 认证：优先用 SSH 密钥（无需输入）；若只能用口令，安装 sshpass 后：
#   SSHPASS='你的口令' ./server/deploy.sh
# 两者都没有时会退化为交互式输入口令（每次 ssh/scp 各问一次）。
#
# 依赖：ssh / scp（OpenSSH）、可选 sshpass。会做的事：
#   1. 建 /opt/travel_system 与 data 目录（已存在则不动，权限 700）
#   2. 上传 server.py / schema.sql / travel-system.service
#   3. 首次部署时安装 systemd 单元并 enable --now
#   4. 之后的部署只重启服务（systemctl restart）
#
# 不会删除、不会覆盖服务器上的 data/travel.db（数据库文件）。
# ---------------------------------------------------------------------------
set -euo pipefail

SSH_HOST="${SSH_HOST:-47.93.87.66}"
SSH_USER="${SSH_USER:-root}"
SSH_PORT="${SSH_PORT:-22}"
REMOTE_DIR="${REMOTE_DIR:-/opt/travel_system}"
SERVICE_NAME="travel-system.service"
RESTART=1

for arg in "$@"; do
    case "$arg" in
        --no-restart) RESTART=0 ;;
        *) echo "未知参数：$arg" >&2; exit 2 ;;
    esac
done

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SSH_OPTS=(-p "$SSH_PORT" -o StrictHostKeyChecking=accept-new)
SCP_OPTS=(-P "$SSH_PORT" -o StrictHostKeyChecking=accept-new)
TARGET="${SSH_USER}@${SSH_HOST}"

# 有 SSHPASS 且装了 sshpass 时自动改用口令认证
if [ -n "${SSHPASS:-}" ] && command -v sshpass >/dev/null 2>&1; then
    SSH=(sshpass -e ssh)
    SCP=(sshpass -e scp)
    echo "==> 使用 sshpass 口令认证"
else
    SSH=(ssh)
    SCP=(scp)
fi

echo "==> 同步服务端文件与 Web 管理后台到 ${TARGET}:${REMOTE_DIR}"
"${SSH[@]}" "${SSH_OPTS[@]}" "$TARGET" "mkdir -p '${REMOTE_DIR}/data' '${REMOTE_DIR}/web' && chmod 700 '${REMOTE_DIR}/data'"
"${SCP[@]}" "${SCP_OPTS[@]}" "$ROOT/server/server.py" "$ROOT/server/schema.sql" \
    "${TARGET}:${REMOTE_DIR}/"
if [ -d "$ROOT/server/web" ]; then
    "${SCP[@]}" -r "${SCP_OPTS[@]}" "$ROOT/server/web/." "${TARGET}:${REMOTE_DIR}/web/"
fi
"${SCP[@]}" "${SCP_OPTS[@]}" "$ROOT/server/travel-system.service" \
    "${TARGET}:/etc/systemd/system/${SERVICE_NAME}"

echo "==> 校验/安装 systemd 单元"
"${SSH[@]}" "${SSH_OPTS[@]}" "$TARGET" bash -s <<EOF
set -e
systemctl daemon-reload
if ! systemctl list-unit-files | grep -q '^${SERVICE_NAME}'; then
    systemctl enable --now ${SERVICE_NAME}
fi
EOF

if [ "$RESTART" = "1" ]; then
    echo "==> 重启服务"
    "${SSH[@]}" "${SSH_OPTS[@]}" "$TARGET" "systemctl restart ${SERVICE_NAME} && sleep 1 && systemctl is-active ${SERVICE_NAME}"
fi

echo "==> 公网健康检查"
curl -fsS --max-time 8 "http://${SSH_HOST}:8710/api/health" && echo

echo "==> 完成。日志：ssh ${TARGET} 'tail -f /var/log/travel_system.log'"
