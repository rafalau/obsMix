#!/usr/bin/env bash
# Run ON the server, inside server/deploy:  ./setup.sh call.example.com [public-ip]
# Makes .env (new TURN_SECRET and ACCESS_KEY, only when there is no .env yet) and starts
# the two containers. Run it again after updating the code: it keeps the .env and rebuilds.
set -euo pipefail
cd "$(dirname "$0")"
DOMAIN="${1:-}"
IP="${2:-}"

if [ ! -f .env ]; then
  [ -n "$DOMAIN" ] || { echo "usage: ./setup.sh <domain> [public-ip]   e.g. ./setup.sh call.example.com"; exit 1; }
  [ -n "$IP" ] || IP="$(curl -4 -fsS https://api.ipify.org || true)"
  [ -n "$IP" ] || { echo "could not find the public IP: pass it as the 2nd argument"; exit 1; }
  TURN_SECRET="$(openssl rand -hex 32)"
  ACCESS_KEY="$(openssl rand -hex 24)"
  sed -e "s|^TURN_SECRET=.*|TURN_SECRET=$TURN_SECRET|" \
      -e "s|^ACCESS_KEY=.*|ACCESS_KEY=$ACCESS_KEY|" \
      -e "s|^TURN_REALM=.*|TURN_REALM=$DOMAIN|" \
      -e "s|203\.0\.113\.10|$IP|g" .env.example > .env
  chmod 600 .env
  echo "new .env made (public IP $IP)"
  echo
  echo "  Access Key for obsMix (Add Input > Video Call > Access Key):"
  echo "  $ACCESS_KEY"
  echo
  echo "  It stays in $(pwd)/.env:  grep ACCESS_KEY .env"
  echo
fi

docker compose up -d --build
docker compose ps
PORT="$(grep '^CALL_PORT=' .env | cut -d= -f2)"
sleep 2
curl -s -o /dev/null -w "health: %{http_code}\n" "http://127.0.0.1:${PORT:-3010}/health" || true
