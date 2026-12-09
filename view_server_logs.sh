#!/usr/bin/env bash
# ==============================================================================
# view_server_logs.sh - Read Mini-METAR server logs, traffic & airport stats
# ==============================================================================
set -euo pipefail

DEFAULT_LAN_SERVER="${MINI_METAR_LAN_SERVER:-pi.local}"
DEFAULT_TUNNEL_SERVER="pi"
SERVER="${SERVER:-}"
SERVER_OVERRIDE=""
FORCE_REMOTE=false
FORCE_LAN=false

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REMOTE_CONTAINER="mini-metar"
REMOTE_LOG_REL="mini-metar/data/mini_metar.log"
LOCAL_LOG="${LOCAL_LOG:-${SCRIPT_DIR}/data/mini_metar.log}"

USAGE="Usage: $(basename "$0") [options]

Traffic & Statistics Views:
  -u, --ips, --stats        List unique visitor IPs, Web/ESP32 split, share & last seen
  -a, --airports            List top queried airports, unique IPs & last seen
  -F, --flash-stats         Summarize /flash visits, USB flash clicks & binary downloads
  -f, --follow              Follow/tail live log output
  -n, --lines N             Show last N lines (default: 50)

Log Filters:
  --web                     Filter for Web UI traffic (client=web)
  --esp32                   Filter for ESP32 device traffic (client=esp32)
  --flash                   Filter for /flash page views, USB flash clicks & downloads
  --access                  Filter for [ACCESS] request entries
  --errors                  Filter for HTTP 4xx/5xx responses or [ERROR] lines

Connection & Source Options:
  --docker, --container     Read from Docker container logs ($REMOTE_CONTAINER) instead of log file
  --local                   Inspect local log file ($LOCAL_LOG) instead of SSH
  -r, --remote, --tunnel    Connect remotely via Cloudflare Tunnel SSH ($DEFAULT_TUNNEL_SERVER)
  --lan, --home             Connect via local home network ($DEFAULT_LAN_SERVER)
  -s, --server HOST         Override SSH server target (auto-detects LAN vs Tunnel by default)
  -h, --help                Show this help message

Examples:
  ./$(basename "$0") -u                  # Unique visitor IPs & Web vs ESP32 request counts
  ./$(basename "$0") -a                  # Most queried airports on metar.n890gf.com
  ./$(basename "$0") -f                  # Live tail server traffic log
  ./$(basename "$0") --esp32 -f          # Live tail ESP32 compact fetches only
  ./$(basename "$0") --web -n 100        # Last 100 Web UI requests
  ./$(basename "$0") --errors            # Inspect HTTP 4xx/5xx or error entries
  ./$(basename "$0") --local -u          # Analyze local dev log file
"

FOLLOW=false
LINES=50
FILTER=""
USE_DOCKER_LOGS=false
STATS_MODE=""
USE_LOCAL=false

while [[ $# -gt 0 ]]; do
  case "$1" in
    -u|--ips|--unique-ips|--stats)
      STATS_MODE="ips"
      shift
      ;;
    -a|--airports)
      STATS_MODE="airports"
      shift
      ;;
    -F|--flash-stats)
      STATS_MODE="flash"
      shift
      ;;
    -f|--follow)
      FOLLOW=true
      shift
      ;;
    -n|--lines)
      if [[ $# -ge 2 && "$2" =~ ^[0-9]+$ ]]; then
        LINES="$2"
        shift 2
      else
        echo "Error: --lines requires a numeric value." >&2
        exit 1
      fi
      ;;
    --web)
      FILTER="client=web"
      shift
      ;;
    --esp32)
      FILTER="client=esp32"
      shift
      ;;
    --flash)
      FILTER="\[FLASH\]|\bflash=|GET /(flash|downloads/)"
      shift
      ;;
    --access)
      FILTER="\[ACCESS\]"
      shift
      ;;
    --errors)
      FILTER="\| [45][0-9][0-9] \||\[ERROR\]"
      shift
      ;;
    --local)
      USE_LOCAL=true
      shift
      ;;
    -r|--remote|--wan|--tunnel)
      FORCE_REMOTE=true
      shift
      ;;
    --lan|--home)
      FORCE_LAN=true
      shift
      ;;
    -s|--server)
      if [[ $# -ge 2 && -n "$2" ]]; then
        SERVER_OVERRIDE="$2"
        shift 2
      else
        echo "Error: --server requires a target host." >&2
        exit 1
      fi
      ;;
    --docker|--container|--journal)
      USE_DOCKER_LOGS=true
      shift
      ;;
    -h|--help)
      echo "$USAGE"
      exit 0
      ;;
    *)
      echo "Unknown option: $1" >&2
      echo "$USAGE" >&2
      exit 1
      ;;
  esac
done

resolve_target_server() {
  if [[ "$USE_LOCAL" = true ]]; then
    return 0
  fi
  if [[ -n "$SERVER_OVERRIDE" ]]; then
    SERVER="$SERVER_OVERRIDE"
    echo "📡 Target Server: $SERVER (explicit override)"
    return 0
  fi
  if [[ -n "$SERVER" ]]; then
    echo "📡 Target Server: $SERVER (environment variable)"
    return 0
  fi
  if [[ "$FORCE_REMOTE" = true ]]; then
    SERVER="$DEFAULT_TUNNEL_SERVER"
    echo "📡 Target Server: $SERVER (Tunnel SSH forced)"
    return 0
  fi
  if [[ "$FORCE_LAN" = true ]]; then
    SERVER="$DEFAULT_LAN_SERVER"
    echo "📡 Target Server: $SERVER (Local LAN forced)"
    return 0
  fi

  if ssh -o ConnectTimeout=2 -o BatchMode=yes "$DEFAULT_LAN_SERVER" true 2>/dev/null; then
    SERVER="$DEFAULT_LAN_SERVER"
    echo "📡 Target Server: $SERVER (Local LAN auto-detected)"
  else
    SERVER="$DEFAULT_TUNNEL_SERVER"
    echo "📡 Target Server: $SERVER (Tunnel SSH auto-detected)"
  fi
}

resolve_target_server

encode_b64() {
  printf '%s' "$1" | base64 | tr -d '\n'
}

# --- Traffic Statistics Views (-u / -a) ---
if [[ -n "$STATS_MODE" ]]; then
  read -r -d '' PY_STATS <<'EOF' || true
import datetime as dt
import re
import sys

mode = sys.argv[1] if len(sys.argv) > 1 else "ips"

def fmt_ts(raw):
    if not raw:
        return "-"
    try:
        parsed = dt.datetime.fromisoformat(raw.replace("Z", "+00:00"))
        if parsed.tzinfo is not None:
            parsed = parsed.astimezone()
        return parsed.strftime("%Y-%m-%d %H:%M:%S")
    except Exception:
        return raw[:19].replace("T", " ")

ip_stats = {}
apt_stats = {}
flash_defs = [
    ("page_visit", "/flash Page Visits"),
    ("crowpanel7_usb", "CrowPanel 7\" USB Flash Clicks"),
    ("crowpanel7_manifest", "CrowPanel 7\" Manifest Fetches"),
    ("crowpanel7_factory", "CrowPanel 7\" Factory .bin"),
    ("crowpanel7_ota", "CrowPanel 7\" OTA .bin"),
    ("waveshare2_usb", "Waveshare 2.0\" USB Flash Clicks"),
    ("waveshare2_manifest", "Waveshare 2.0\" Manifest Fetches"),
    ("waveshare2_factory", "Waveshare 2.0\" Factory .bin"),
    ("waveshare2_ota", "Waveshare 2.0\" OTA .bin"),
    ("source_zip", "Full Source ZIP Downloads"),
    ("store_click", "Store / Wiki Link Clicks"),
    ("copy_cli", "CLI Command Copies"),
]
flash_stats = {k: {"label": lbl, "count": 0, "ips": set(), "last": ""} for k, lbl in flash_defs}
flash_ips = set()
flash_total = 0
total_req = 0
total_web = 0
total_esp32 = 0

def rec_flash(key, ip, ts_raw):
    global flash_total
    if key not in flash_stats:
        return
    b = flash_stats[key]
    b["count"] += 1
    b["ips"].add(ip)
    flash_ips.add(ip)
    flash_total += 1
    if ts_raw > b["last"]:
        b["last"] = ts_raw

for line in sys.stdin:
    if "[FLASH] IP: " in line:
        ts_raw = line.split(" ", 1)[0].strip()
        parts = [p.strip() for p in line.split(" | ")]
        m_ip = re.search(r"\[FLASH\] IP:\s*(\S+)", parts[0])
        if not m_ip:
            continue
        ip = m_ip.group(1)
        ev = ""
        board = ""
        for p in parts[1:]:
            if p.startswith("event="):
                ev = p.split("=", 1)[1].strip()
            elif p.startswith("board="):
                board = p.split("=", 1)[1].strip()
        if ev == "web_flash_click":
            rec_flash("waveshare2_usb" if board == "waveshare2" else "crowpanel7_usb", ip, ts_raw)
        elif ev == "store_click":
            rec_flash("store_click", ip, ts_raw)
        elif ev == "copy_cli":
            rec_flash("copy_cli", ip, ts_raw)
        continue

    if "[ACCESS] IP: " not in line:
        continue
    ts_raw = line.split(" ", 1)[0].strip()
    parts = [p.strip() for p in line.split(" | ")]
    m_ip = re.search(r"\[ACCESS\] IP:\s*(\S+)", parts[0])
    if not m_ip:
        continue
    ip = m_ip.group(1)
    req_part = parts[1] if len(parts) > 1 else ""
    client = "web"
    apt = ""
    flash_tag = ""
    for p in parts[1:]:
        if p.startswith("client="):
            client = p.split("=", 1)[1].strip() or "web"
        elif p.startswith("apt="):
            apt = p.split("=", 1)[1].strip().upper()
        elif p.startswith("flash="):
            flash_tag = p.split("=", 1)[1].strip()

    if not req_part.startswith("HEAD "):
        if not flash_tag:
            if req_part.startswith("GET /flash ") or req_part == "GET /flash":
                flash_tag = "page"
            elif req_part.startswith("GET /downloads/manifest-crowpanel7.json"):
                flash_tag = "manifest:crowpanel7"
            elif req_part.startswith("GET /downloads/manifest-waveshare2.json"):
                flash_tag = "manifest:waveshare2"
            elif req_part.startswith("GET /downloads/mini-metar-crowpanel7-factory.bin"):
                flash_tag = "bin:crowpanel7-factory"
            elif req_part.startswith("GET /downloads/mini-metar-crowpanel7-ota.bin"):
                flash_tag = "bin:crowpanel7-ota"
            elif req_part.startswith("GET /downloads/mini-metar-waveshare2-factory.bin"):
                flash_tag = "bin:waveshare2-factory"
            elif req_part.startswith("GET /downloads/mini-metar-waveshare2-ota.bin"):
                flash_tag = "bin:waveshare2-ota"
            elif req_part.startswith("GET /downloads/mini-metar-source.zip"):
                flash_tag = "zip:source"
        tag_map = {
            "page": "page_visit",
            "manifest:crowpanel7": "crowpanel7_manifest",
            "bin:crowpanel7-factory": "crowpanel7_factory",
            "bin:crowpanel7-ota": "crowpanel7_ota",
            "manifest:waveshare2": "waveshare2_manifest",
            "bin:waveshare2-factory": "waveshare2_factory",
            "bin:waveshare2-ota": "waveshare2_ota",
            "zip:source": "source_zip",
        }
        if flash_tag in tag_map:
            rec_flash(tag_map[flash_tag], ip, ts_raw)

    total_req += 1
    if client == "esp32":
        total_esp32 += 1
    else:
        total_web += 1

    rec = ip_stats.setdefault(ip, {"total": 0, "web": 0, "esp32": 0, "last": ""})
    rec["total"] += 1
    if client == "esp32":
        rec["esp32"] += 1
    else:
        rec["web"] += 1
    if ts_raw > rec["last"]:
        rec["last"] = ts_raw

    if apt:
        arec = apt_stats.setdefault(apt, {"total": 0, "web": 0, "esp32": 0, "ips": set(), "last": ""})
        arec["total"] += 1
        arec["ips"].add(ip)
        if client == "esp32":
            arec["esp32"] += 1
        else:
            arec["web"] += 1
        if ts_raw > arec["last"]:
            arec["last"] = ts_raw

if mode == "flash":
    print("=" * 86)
    print(f"  Mini-METAR Flash & Download Activity ({flash_total} Events | {len(flash_ips)} Unique IPs)")
    print("=" * 86)
    print("  {:<36} {:>9} {:>11}  {:<19}".format(
        "ACTION", "COUNT", "UNIQUE IPS", "LAST SEEN"
    ))
    print("  " + "-" * 80)
    for k, _ in flash_defs:
        b = flash_stats[k]
        print("  {:<36} {:>9} {:>11}  {:<19}".format(
            b["label"], b["count"], len(b["ips"]), fmt_ts(b["last"])
        ))
    print("=" * 86)
elif mode == "airports":
    rows = sorted(
        apt_stats.items(),
        key=lambda kv: (kv[1]["total"], len(kv[1]["ips"]), kv[0]),
        reverse=True,
    )
    print("=" * 84)
    print(f"  Mini-METAR Top Queried Airports ({len(rows)} Airports)")
    print("=" * 84)
    if not rows:
        print("  No /api/station airport queries recorded in logs yet.")
    else:
        print("  {:<10} {:>9} {:>10} {:>7} {:>7}  {:<19}".format(
            "AIRPORT", "REQUESTS", "UNIQUE IPS", "WEB", "ESP32", "LAST SEEN"
        ))
        print("  " + "-" * 78)
        for apt, info in rows:
            print("  {:<10} {:>9} {:>10} {:>7} {:>7}  {:<19}".format(
                apt, info["total"], len(info["ips"]), info["web"], info["esp32"], fmt_ts(info["last"])
            ))
    print("=" * 84)
else:
    rows = sorted(
        ip_stats.items(),
        key=lambda kv: (kv[1]["total"], kv[1]["web"], kv[1]["esp32"], kv[0]),
        reverse=True,
    )
    print("=" * 92)
    print(f"  Mini-METAR Visitor Traffic ({len(rows)} Unique IPs | {total_req} Requests: {total_web} Web, {total_esp32} ESP32)")
    print("=" * 92)
    if not rows:
        print("  No [ACCESS] records found in logs yet.")
    else:
        print("  {:<9} {:<28} {:>7} {:>7} {:>7}  {:<19}".format(
            "REQUESTS", "IP ADDRESS", "WEB", "ESP32", "SHARE", "LAST SEEN"
        ))
        print("  " + "-" * 86)
        for ip, info in rows:
            pct = (info["total"] * 100.0 / total_req) if total_req > 0 else 0.0
            print("  {:<9} {:<28} {:>7} {:>7} {:>6.1f}%  {:<19}".format(
                info["total"], ip[:28], info["web"], info["esp32"], pct, fmt_ts(info["last"])
            ))
    print("=" * 92)
EOF

  if [[ "$USE_LOCAL" = true ]]; then
    echo "📊 Analyzing traffic from local log ($LOCAL_LOG)..."
    if ls "${LOCAL_LOG}"* >/dev/null 2>&1; then
      cat "${LOCAL_LOG}"* 2>/dev/null | python3 -c "$PY_STATS" "$STATS_MODE"
    else
      echo "❌ Local log file $LOCAL_LOG not found." >&2
      exit 1
    fi
  else
    echo "📡 Querying traffic statistics from server ($SERVER)..."
    ENCODED_PY="$(encode_b64 "$PY_STATS")"
    if [[ "$USE_DOCKER_LOGS" = true ]]; then
      READ_CMD="docker logs '$REMOTE_CONTAINER' 2>&1"
    else
      READ_CMD="if ls \"\$HOME/${REMOTE_LOG_REL}\"* >/dev/null 2>&1; then cat \"\$HOME/${REMOTE_LOG_REL}\"*; fi"
    fi
    ssh "$SERVER" "($READ_CMD) | python3 -c \"import base64, sys; sys.argv=[sys.argv[0], '$STATS_MODE']; exec(base64.b64decode('$ENCODED_PY').decode())\""
  fi
  exit 0
fi

# --- Standard Log Viewing / Tailing ---
if [[ "$USE_LOCAL" = true ]]; then
  echo "📄 Reading local log ($LOCAL_LOG)..."
  if [[ ! -f "$LOCAL_LOG" ]]; then
    echo "❌ Local log file $LOCAL_LOG not found." >&2
    exit 1
  fi
  if [[ "$FOLLOW" = true ]]; then
    if [[ -n "$FILTER" ]]; then
      tail -n "$LINES" -f "$LOCAL_LOG" | grep -E --line-buffered "$FILTER"
    else
      tail -n "$LINES" -f "$LOCAL_LOG"
    fi
  else
    if [[ -n "$FILTER" ]]; then
      tail -n "$LINES" "$LOCAL_LOG" | grep -E "$FILTER" || echo "  (No matching entries found for filter: $FILTER)"
    else
      tail -n "$LINES" "$LOCAL_LOG"
    fi
  fi
  exit 0
fi

echo "📡 Connecting to server ($SERVER)..."
if [[ "$USE_DOCKER_LOGS" = true ]]; then
  DOCKER_CMD="docker logs --tail $LINES"
  if [[ "$FOLLOW" = true ]]; then
    DOCKER_CMD="$DOCKER_CMD -f"
  fi
  CMD="$DOCKER_CMD '$REMOTE_CONTAINER' 2>&1"
  if [[ -n "$FILTER" ]]; then
    if [[ "$FOLLOW" = true ]]; then
      CMD="{ $CMD; } | grep -E --line-buffered '$FILTER'"
    else
      CMD="{ $CMD; } | grep -E '$FILTER' || echo '  (No matching entries found for filter: $FILTER)'"
    fi
  fi
else
  REMOTE_LOG="\$HOME/${REMOTE_LOG_REL}"
  CMD="if [ -f \"$REMOTE_LOG\" ]; then tail -n $LINES"
  if [[ "$FOLLOW" = true ]]; then
    CMD="$CMD -f"
  fi
  CMD="$CMD \"$REMOTE_LOG\""
  if [[ -n "$FILTER" ]]; then
    if [[ "$FOLLOW" = true ]]; then
      CMD="$CMD | grep -E --line-buffered '$FILTER'"
    else
      CMD="$CMD | grep -E '$FILTER' || echo '  (No matching entries found for filter: $FILTER)'"
    fi
  fi
  CMD="$CMD; else echo 'Log file $REMOTE_LOG not found yet on server. (Make sure container $REMOTE_CONTAINER has run)'; fi"
fi

ssh "$SERVER" "$CMD"
