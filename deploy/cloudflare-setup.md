# Hosting Mini-METAR at `metar.n890gf.com` Behind Cloudflare

## Current Cloudflare Setup (Already Configured)

- **DNS Record**: Proxied `CNAME` `metar.n890gf.com` → `<your-tunnel-id>.cfargotunnel.com`
- **Tunnel (`n890gf-home`)**: Routes `metar.n890gf.com` → `http://127.0.0.1:3075` directly on the Pi.

## Deploy / Update on the Pi (One Command)

From your Mac in the project directory:

```sh
./deploy/deploy-pi.sh
```

This syncs `package.json`, `server/`, `public/`, and `deploy/` to `~/mini-metar` on `pi`, builds/starts `mini-metar` with Docker Compose on port `3075` (override with `MINI_METAR_PORT=...`), and verifies `/api/health`.

## Recommended Cloudflare & ESP32 Settings

- **SSL/TLS**: Full (strict) + Always Use HTTPS.
- **Caching**: `/api/station` returns `Cache-Control: public, max-age=60` and `/api/health` returns `no-store`.
- **ESP32 Access**: Point `API_BASE_URL` in `esp32/include/config.h` to `https://metar.n890gf.com` (or `http://<PI_LAN_IP>:3075` on your local network).
