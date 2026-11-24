"""RTSP test server for obsMix's --selftest (docs/28), UDP transport only: answers OPTIONS / DESCRIBE /
SETUP / PLAY / TEARDOWN and, on PLAY, starts ffmpeg sending H.264 1080p30 test bars and a 440 Hz AAC
tone as RTP to the client's ports. A path containing "drop" stops sending 3 s after PLAY (every other connection),
leaving the session open (a pulled cable): the client must notice and connect again.

Usage: python scripts/rtsp-test-server.py <ffmpeg> [port]     (then OBSMIX_SELFTEST_RTSP=127.0.0.1:8554/test)"""
import os, re, socket, subprocess, sys, tempfile, threading

FFMPEG = sys.argv[1]
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 8554
SRC = ['-nostdin', '-re', '-f', 'lavfi', '-i', 'testsrc2=size=1920x1080:rate=30',
       '-re', '-f', 'lavfi', '-i', 'sine=frequency=440:sample_rate=48000']
VENC = ['-map', '0:v', '-c:v', 'libx264', '-preset', 'ultrafast', '-tune', 'zerolatency', '-g', '30',
        '-pix_fmt', 'yuv420p', '-payload_type', '96']
AENC = ['-map', '1:a', '-c:a', 'aac', '-b:a', '128k', '-ac', '2', '-payload_type', '97']


def make_sdp():
    sdp = os.path.join(tempfile.gettempdir(), 'obsmix_rtsp_test.sdp')
    subprocess.run([FFMPEG, '-hide_banner', '-loglevel', 'error'] + SRC + VENC + ['-t', '1'] +
                   ['-f', 'rtp', 'rtp://127.0.0.1:40000'] + AENC + ['-t', '1', '-f', 'rtp', 'rtp://127.0.0.1:40002',
                                                                    '-sdp_file', sdp], check=True)
    text = open(sdp).read().replace('\r\n', '\n')
    out, track = [], 0
    for line in text.split('\n'):
        if not line:
            continue
        if line.startswith('c='):
            line = 'c=IN IP4 0.0.0.0'
        out.append(line)
        if line.startswith('m='):
            out.append('a=control:track%d' % track)
            track += 1
    return '\r\n'.join(out) + '\r\n'


SDP = make_sdp()
plays = {}
print(SDP, flush=True)


def serve(conn, addr):
    ports = {}
    proc = None
    buf = b''
    try:
        while True:
            data = conn.recv(4096)
            if not data:
                break
            buf += data
            while b'\r\n\r\n' in buf:
                head, buf = buf.split(b'\r\n\r\n', 1)
                lines = head.decode().split('\r\n')
                method, url = lines[0].split(' ')[:2]
                hdr = {l.split(':', 1)[0].strip().lower(): l.split(':', 1)[1].strip() for l in lines[1:] if ':' in l}
                cseq = hdr.get('cseq', '0')
                extra, body = '', ''
                if method == 'OPTIONS':
                    extra = 'Public: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN\r\n'
                elif method == 'DESCRIBE':
                    base = url if url.endswith('/') else url + '/'
                    extra = 'Content-Type: application/sdp\r\nContent-Base: %s\r\n' % base
                    body = SDP
                elif method == 'SETUP':
                    t = hdr.get('transport', '')
                    m = re.search(r'client_port=(\d+)-(\d+)', t)
                    if not m:
                        conn.sendall(('RTSP/1.0 461 Unsupported Transport\r\nCSeq: %s\r\n\r\n' % cseq).encode())
                        continue
                    track = 0 if url.rstrip('/').endswith('track0') else 1
                    ports[track] = int(m.group(1))
                    extra = ('Transport: RTP/AVP;unicast;client_port=%s-%s;server_port=50000-50001\r\nSession: 1234\r\n'
                             % (m.group(1), m.group(2)))
                elif method == 'PLAY':
                    extra = 'Session: 1234\r\n'
                    if proc:
                        proc.kill()
                    cmd = [FFMPEG, '-hide_banner', '-loglevel', 'error'] + SRC
                    if 0 in ports:
                        cmd += VENC + ['-f', 'rtp', 'rtp://%s:%d' % (addr[0], ports[0])]
                    if 1 in ports:
                        cmd += AENC + ['-f', 'rtp', 'rtp://%s:%d' % (addr[0], ports[1])]
                    proc = subprocess.Popen(cmd)
                    print('PLAY ->', ports, url, flush=True)
                    if 'drop' in url:
                        plays[url] = plays.get(url, 0) + 1
                        if plays[url] % 2 == 1: # every other connection drops (the next one stays)
                            threading.Timer(3.0, proc.kill).start()
                elif method == 'TEARDOWN':
                    extra = 'Session: 1234\r\n'
                resp = 'RTSP/1.0 200 OK\r\nCSeq: %s\r\n%s' % (cseq, extra)
                if body:
                    resp += 'Content-Length: %d\r\n' % len(body)
                conn.sendall((resp + '\r\n' + body).encode())
                if method == 'TEARDOWN':
                    raise ConnectionResetError
    except (ConnectionResetError, OSError):
        pass
    finally:
        if proc:
            proc.kill()
        conn.close()
        print('closed', addr, flush=True)


srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(('127.0.0.1', PORT))
srv.listen(4)
print('listening', PORT, flush=True)
while True:
    c, a = srv.accept()
    threading.Thread(target=serve, args=(c, a), daemon=True).start()
