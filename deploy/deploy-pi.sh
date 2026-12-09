#!/usr/bin/env bash
set -euo pipefail

HOST="${1:-pi}"
REMOTE_DIR="${REMOTE_DIR:-~/mini-metar}"
PORT="${MINI_METAR_PORT:-3075}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

echo "Syncing Mini-METAR to ${HOST}:${REMOTE_DIR}..."
ssh "${HOST}" "mkdir -p ${REMOTE_DIR}/deploy ${REMOTE_DIR}/data"
rsync -avz --delete \
  --exclude '.git' \
  --exclude 'node_modules' \
  --exclude 'esp32' \
  --exclude 'test' \
  "${PROJECT_DIR}/package.json" \
  "${PROJECT_DIR}/server" \
  "${PROJECT_DIR}/public" \
  "${PROJECT_DIR}/deploy" \
  "${HOST}:${REMOTE_DIR}/"

echo "Building and starting container on port ${PORT}..."
ssh "${HOST}" "cd ${REMOTE_DIR} && if [ -f data/docker-compose.local.yml ]; then MINI_METAR_PORT=${PORT} docker compose -f deploy/docker-compose.yml -f data/docker-compose.local.yml up -d --build; else MINI_METAR_PORT=${PORT} docker compose -f deploy/docker-compose.yml up -d --build; fi"

echo "Waiting for health check..."
ssh "${HOST}" "for i in 1 2 3 4 5 6 7 8 9 10; do curl -fsS http://127.0.0.1:${PORT}/api/health && exit 0; sleep 1; done; echo 'Health check failed' >&2; exit 1"

echo ""
echo "Mini-METAR container is running on ${HOST} port ${PORT}."
echo "Cloudflare Tunnel (n890gf-home) routes metar.n890gf.com -> http://127.0.0.1:${PORT}."
echo "Live URL: https://metar.n890gf.com"
