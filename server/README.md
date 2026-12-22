# obsMix Video Call server

Signaling server and guest page for obsMix's **Video Call** input. Guests join from a browser
(computer or phone) with a link; obsMix receives them as inputs with sound.

**Em português:** <https://obsmix.com.br/servidor-call.html>

The picture and sound go straight from the guest to obsMix (peer to peer). This server only
introduces them to each other, serves the guest page and, when a direct connection is
impossible (strict firewalls, mobile networks), relays the call through its TURN server.

Each operator runs their own server. obsMix does not come with a public one.

```
guest's browser ──HTTPS/WebSocket──► nginx ──► call (Node.js, this folder)  ◄──HTTPS── obsMix
        │                                                                        │
        └──────────────── picture and sound: direct, or through turn (coturn) ───┘
```

| File | What |
|---|---|
| `server.js`, `public/` | the server (Node.js, only dependency `ws`) and the guest page |
| `deploy/docker-compose.yml` | two containers: `call` (this server) and `turn` (coturn 4.6.3) |
| `deploy/.env.example` | settings; `deploy/setup.sh` makes the real `.env` with new secrets |
| `deploy/setup.sh` | run on the server: makes `.env` the first time and (re)starts the containers |
| `deploy/nginx-call.example.com.conf` | HTTPS in front of `call` |
| `deploy/docker-compose.local.yml` | local test only (lets TURN reach private addresses) |

## What you need

- A Linux server with a **public IP address** (any VPS: 1 vCPU and 1 GB of RAM are plenty; each
  container uses about 15 MB). Ubuntu 24.04 or Debian 12/13 below.
- A **domain or subdomain** pointing to it, for example `call.example.com`. Browsers only give
  a page the camera and microphone over HTTPS.
- These ports open on the server (and in the provider's firewall, if it has one):

| Port | Protocol | For |
|---|---|---|
| 22 | TCP | SSH |
| 80, 443 | TCP | HTTPS (guest page, obsMix) and the certificate |
| 3478 | UDP and TCP | TURN |
| 49160–49200 | UDP | TURN media relay |

All examples use `call.example.com` and `203.0.113.10`: replace them with your domain and your
server's IP address.

## Install

### 1. DNS

At your domain's DNS, create an **A** record `call` → `203.0.113.10`.

With Cloudflare: the proxy (orange cloud) may stay **on** for HTTPS, but TURN always goes
straight to the IP address (UDP does not pass through the proxy). `setup.sh` already writes the
IP into `TURN_URLS`.

### 2. Software on the server

```bash
sudo apt update
sudo apt install -y docker.io docker-compose-v2 nginx certbot python3-certbot-nginx git openssl curl
sudo usermod -aG docker $USER     # then log out and back in
```

(Or Docker from docker.com, if your distribution's is old. `docker compose version` must work.)

### 3. Firewall

```bash
sudo ufw allow OpenSSH
sudo ufw allow 'Nginx Full'
sudo ufw allow 3478/udp
sudo ufw allow 3478/tcp
sudo ufw allow 49160:49200/udp
sudo ufw enable
```

If your provider has its own firewall (DigitalOcean Cloud Firewall, AWS security groups,
Hetzner Firewall, Oracle security lists...), open the same ports there too. A guest that stays
"connecting" is almost always TURN blocked by one of these firewalls.

### 4. The server code

Only the `server/` folder is needed. Either clone the repository:

```bash
git clone --depth 1 https://github.com/rafalau/obsMix.git
cd obsMix/server/deploy
```

or copy the folder from your computer: `rsync -a --exclude node_modules server/ you@203.0.113.10:obsmix-call/`.

### 5. Start

```bash
./setup.sh call.example.com            # the public IP is found by itself; or: ./setup.sh call.example.com 203.0.113.10
```

The first time it creates `.env` with a new `TURN_SECRET` and a new `ACCESS_KEY`, and prints
the **Access Key**. Keep it: obsMix needs it. It stays only in `.env` on the server
(`grep ACCESS_KEY .env`). It ends with `health: 200`.

### 6. HTTPS (nginx)

```bash
sudo certbot certonly --nginx -d call.example.com
sed 's/call\.example\.com/YOUR.DOMAIN/g' nginx-call.example.com.conf | sudo tee /etc/nginx/sites-available/obsmix-call >/dev/null
sudo ln -s /etc/nginx/sites-available/obsmix-call /etc/nginx/sites-enabled/
sudo nginx -t && sudo systemctl reload nginx
```

Certbot renews the certificate by itself. With Cloudflare's proxy on, you can use Cloudflare's
origin certificate in the two `ssl_certificate` lines instead.

Check: `https://call.example.com/health` answers `ok`.

### 7. obsMix

**Add Input › Video Call**: a name for the guest, **Call Server** `https://call.example.com` and
the **Access Key** from step 5. Then right-click the input › **Copy Guest Link** and send it to
the guest. Each Video Call input is one room with its own link.

## Update

```bash
cd obsMix && git pull
cd server/deploy && ./setup.sh
```

`setup.sh` keeps the existing `.env` and rebuilds. Rooms in progress drop for a moment and
reconnect by themselves.

## Settings (`deploy/.env`)

| Variable | Default | What |
|---|---|---|
| `ACCESS_KEY` | — | only an obsMix with this key opens rooms; guests only join open rooms. **Always set it** on a server on the internet. |
| `TURN_SECRET` | — | shared by `call` and coturn; the credentials it makes last 12 h (`TURN_TTL`, seconds) and are only handed out with an open room's link |
| `TURN_EXTERNAL_IP` | — | the server's public IP address |
| `TURN_URLS` | — | the TURN addresses sent to obsMix and guests |
| `TURN_REALM` | `obsmix-call` | your domain |
| `TURN_MIN_PORT`, `TURN_MAX_PORT` | 49160, 49200 | TURN relay ports (open them in the firewall) |
| `CALL_PORT` | 3010 | local port nginx forwards to |
| `STUN_URLS` | Google's STUN | comma-separated |

TURN limits (in `docker-compose.yml`): 8 relayed sessions per credential, 64 in total and
12 Mbps each. It never relays to private or loopback addresses, so the server's other services
stay out of reach.

## Test without a server

On your own computer, with Node.js 18 or newer, without TURN (guests on the same network):

```bash
cd server
npm install
ACCESS_KEY=test node server.js          # Windows PowerShell: $env:ACCESS_KEY="test"; node server.js
```

In obsMix: Call Server `http://127.0.0.1:8090`, Access Key `test`. A browser only opens the
camera on `localhost` or HTTPS, so a guest on another device needs the real server.

With Docker and TURN on a local machine:

```bash
cd server/deploy
cp .env.example .env      # TURN_EXTERNAL_IP and TURN_URLS with this machine's IP address
docker compose -f docker-compose.yml -f docker-compose.local.yml up -d --build
```

Test guest: `http://localhost:3010/call/<room>?test=1&relay=1` (`relay=1` forces the call through TURN).

## Problems

| Symptom | Likely cause |
|---|---|
| obsMix: "Call server: wrong access key" | the Access Key in obsMix is not the server's `ACCESS_KEY` |
| Guest stays "connecting" | TURN blocked: ports 3478 UDP/TCP and 49160–49200 UDP, in ufw **and** the provider's firewall; or a wrong `TURN_EXTERNAL_IP` |
| Guest page waits "for the studio" | no obsMix has opened that room: the Video Call input must exist in an open obsMix |
| Camera does not open on the guest's phone | the page is not on HTTPS, or the browser blocked the camera (site settings) |
| obsMix drops the call after a minute | nginx without `proxy_buffering off` and long timeouts (use the example conf) |

Logs: `docker compose logs -f call` and `docker compose logs -f turn` (inside `server/deploy`).
More about the Video Call: [docs/25-video-call.md](../docs/25-video-call.md).
