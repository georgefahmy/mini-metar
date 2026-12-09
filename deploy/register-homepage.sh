#!/usr/bin/env bash
set -euo pipefail

HOST="${1:-pi}"

echo "Registering Mini-METAR inside n890gf-home container on ${HOST}..."
ssh "${HOST}" "docker exec -i n890gf-home python3 -" <<'PY'
import json
import os
import tempfile

apps_path = "/data/apps.json"
entry = {
    "id": "metar",
    "name": "Mini-METAR",
    "url": "https://metar.n890gf.com",
    "description": "Live US aviation METAR breakdown, density altitude, and runway wind display.",
    "icon": "compass",
    "health_url": "http://127.0.0.1:3075/api/health",
    "auth_mode": "public",
}

with open(apps_path, "r", encoding="utf-8") as f:
    data = json.load(f)

public_list = data.setdefault("public", [])
existing = next((item for item in public_list if item.get("id") == "metar"), None)
if existing is not None:
    existing.update(entry)
    action = "updated"
else:
    public_list.append(entry)
    action = "added"

parent = os.path.dirname(apps_path)
fd, tmp_path = tempfile.mkstemp(prefix=".apps.", suffix=".json", dir=parent)
try:
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2)
        f.write("\n")
    os.chmod(tmp_path, 0o600)
    os.replace(tmp_path, apps_path)
except Exception:
    if os.path.exists(tmp_path):
        os.unlink(tmp_path)
    raise

print(f"Mini-METAR {action} in {apps_path}.")
PY

echo "Verifying https://n890gf.com/api/public..."
curl -fsS "https://n890gf.com/api/public" | grep -q '"id": *"metar"'
echo "Verified: Mini-METAR is live on https://n890gf.com!"
