#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
DOWNLOADS_DIR="${PROJECT_DIR}/public/downloads"

SKIP_BUILD=0
for arg in "$@"; do
  case "$arg" in
    --skip-build) SKIP_BUILD=1 ;;
    *)
      echo "Unknown option: $arg" >&2
      echo "Usage: $0 [--skip-build]" >&2
      exit 1
      ;;
  esac
done

PIO_BIN="$(command -v pio || echo "${HOME}/.local/bin/pio")"
if [[ "$SKIP_BUILD" -eq 0 ]]; then
  if [[ ! -x "$PIO_BIN" ]]; then
    echo "PlatformIO (pio) not found at $PIO_BIN" >&2
    exit 1
  fi
  echo "==> Building elecrow-crowpanel-7..."
  "$PIO_BIN" run -d "${PROJECT_DIR}/esp32" -e elecrow-crowpanel-7
  echo "==> Building waveshare-s3-touch-lcd-2..."
  "$PIO_BIN" run -d "${PROJECT_DIR}/esp32" -e waveshare-s3-touch-lcd-2
fi

ESPTOOL_PY="${HOME}/.platformio/packages/tool-esptoolpy/esptool.py"
BOOT_APP0="${HOME}/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"

if [[ ! -f "$ESPTOOL_PY" ]]; then
  echo "esptool.py not found at $ESPTOOL_PY" >&2
  exit 1
fi
if [[ ! -f "$BOOT_APP0" ]]; then
  echo "boot_app0.bin not found at $BOOT_APP0" >&2
  exit 1
fi

mkdir -p "$DOWNLOADS_DIR"

merge_board() {
  local env_name="$1"
  local slug="$2"
  local build_dir="${PROJECT_DIR}/esp32/.pio/build/${env_name}"
  local factory_out="${DOWNLOADS_DIR}/mini-metar-${slug}-factory.bin"
  local ota_out="${DOWNLOADS_DIR}/mini-metar-${slug}-ota.bin"

  for f in bootloader.bin partitions.bin firmware.bin; do
    if [[ ! -f "${build_dir}/${f}" ]]; then
      echo "Missing ${build_dir}/${f}. Run without --skip-build first." >&2
      exit 1
    fi
  done

  echo "==> Merging 0x0 factory image for ${slug} (${env_name})..."
  python3 "$ESPTOOL_PY" --chip esp32s3 merge_bin \
    --output "$factory_out" \
    --flash_mode keep --flash_freq keep --flash_size keep \
    0x0 "${build_dir}/bootloader.bin" \
    0x8000 "${build_dir}/partitions.bin" \
    0xe000 "$BOOT_APP0" \
    0x10000 "${build_dir}/firmware.bin"

  cp "${build_dir}/firmware.bin" "$ota_out"
}

merge_board "elecrow-crowpanel-7" "crowpanel7"
merge_board "waveshare-s3-touch-lcd-2" "waveshare2"

PKG_VERSION="$(node -e "const fs=require('fs'); console.log(JSON.parse(fs.readFileSync('${PROJECT_DIR}/package.json','utf8')).version);")"
DATE_TAG="$(date -u +%Y%m%d)"
RELEASE_VERSION="${PKG_VERSION}-${DATE_TAG}"
BUILT_AT_UTC="$(date -u +%Y-%m-%dT%H:%M:%SZ)"

cat > "${DOWNLOADS_DIR}/manifest-crowpanel7.json" <<EOF
{
  "name": "Mini-METAR · CrowPanel 7.0\" Display",
  "version": "${RELEASE_VERSION}",
  "new_install_prompt_erase": true,
  "builds": [
    {
      "chipFamily": "ESP32-S3",
      "parts": [
        { "path": "mini-metar-crowpanel7-factory.bin", "offset": 0 }
      ]
    }
  ]
}
EOF

cat > "${DOWNLOADS_DIR}/manifest-waveshare2.json" <<EOF
{
  "name": "Mini-METAR · Waveshare 2.0\" Touch Display",
  "version": "${RELEASE_VERSION}",
  "new_install_prompt_erase": true,
  "builds": [
    {
      "chipFamily": "ESP32-S3",
      "parts": [
        { "path": "mini-metar-waveshare2-factory.bin", "offset": 0 }
      ]
    }
  ]
}
EOF

echo "==> Packaging clean source archive..."
STAGE_ROOT="$(mktemp -d)"
trap 'rm -rf "$STAGE_ROOT"' EXIT
STAGE_DIR="${STAGE_ROOT}/mini-metar"
mkdir -p "$STAGE_DIR"

rsync -a \
  --exclude '.git' \
  --exclude 'node_modules' \
  --exclude 'data' \
  --exclude '.DS_Store' \
  --exclude '*.log' \
  --exclude 'public/downloads' \
  --exclude 'esp32/.pio' \
  --exclude 'esp32/include/config.h' \
  "${PROJECT_DIR}/README.md" \
  "${PROJECT_DIR}/package.json" \
  "${PROJECT_DIR}/server" \
  "${PROJECT_DIR}/public" \
  "${PROJECT_DIR}/deploy" \
  "${PROJECT_DIR}/test" \
  "${PROJECT_DIR}/scripts" \
  "${PROJECT_DIR}/esp32" \
  "${STAGE_DIR}/"

SOURCE_ZIP="${DOWNLOADS_DIR}/mini-metar-source.zip"
rm -f "$SOURCE_ZIP"
(cd "$STAGE_ROOT" && zip -qr "$SOURCE_ZIP" mini-metar)

echo "==> Writing release.json..."
node - "$DOWNLOADS_DIR" "$RELEASE_VERSION" "$BUILT_AT_UTC" <<'EOF'
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');

const [downloadsDir, version, builtAtUtc] = process.argv.slice(2);
const entries = {
  crowpanel7Factory: 'mini-metar-crowpanel7-factory.bin',
  crowpanel7Ota: 'mini-metar-crowpanel7-ota.bin',
  waveshare2Factory: 'mini-metar-waveshare2-factory.bin',
  waveshare2Ota: 'mini-metar-waveshare2-ota.bin',
  sourceZip: 'mini-metar-source.zip'
};

const files = {};
for (const [key, filename] of Object.entries(entries)) {
  const fullPath = path.join(downloadsDir, filename);
  const buf = fs.readFileSync(fullPath);
  const sha256 = crypto.createHash('sha256').update(buf).digest('hex');
  files[key] = {
    file: filename,
    path: '/downloads/' + filename,
    bytes: buf.length,
    sha256
  };
}

const manifest = {
  version,
  builtAtUtc,
  files
};

fs.writeFileSync(path.join(downloadsDir, 'release.json'), JSON.stringify(manifest, null, 2) + '\n');
EOF

ls -lh "$DOWNLOADS_DIR"
echo "Done: ${DOWNLOADS_DIR}/release.json (${RELEASE_VERSION})"
