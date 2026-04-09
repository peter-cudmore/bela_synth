#!/usr/bin/env bash
# Build the webapp and deploy to Bela over SSH.
# Usage: ./deploy.sh [bela-hostname]
#   Default hostname: bela.local

set -e

BELA_HOST="${1:-bela.local}"
BELA_USER="root"
WEBAPP_DIR="$(cd "$(dirname "$0")" && pwd)/packages/webapp"
REMOTE_PATH="/root/bass_synth/webapp"

echo "Building webapp..."
cd "$WEBAPP_DIR"
npx pnpm run build

echo "Deploying to ${BELA_USER}@${BELA_HOST}:${REMOTE_PATH}..."
ssh "${BELA_USER}@${BELA_HOST}" "mkdir -p ${REMOTE_PATH}"
scp -r dist/* "${BELA_USER}@${BELA_HOST}:${REMOTE_PATH}/"

echo "Done. Webapp available at http://${BELA_HOST}/"
