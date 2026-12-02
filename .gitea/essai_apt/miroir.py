"""Fake mirror of the Ubuntu archive, for the trial of apt_update's fallback (.gitea/essai_apt/essai.sh).

It listens on 127.0.0.1:80, where /etc/hosts sends the archive hosts, relays each request to the real archive, through
the http proxy apt would have taken (the runner's cache) or, without a proxy, to the addresses resolved before the
diversion, and alters one byte of what it serves under dists/<suite>/main/binary-amd64/ (indexes and by-hash). The
InRelease is the real one, signed: its hashes do not match the altered index, which is the Hash Sum mismatch of an
inconsistent mirror.

The line `miroir : servi altéré …` it writes to stderr is read by essai.sh, which looks for `servi altéré` in it.

usage: python3 miroir.py <suite> <proxy host:port | DIRECT> <host>=<address> [<host>=<address>...]
"""
import http.client
import http.server
import sys

SUITE = sys.argv[1]
PROXY = None if sys.argv[2] == 'DIRECT' else sys.argv[2].rsplit(':', 1)
AMONT = dict(arg.split('=', 1) for arg in sys.argv[3:])
ALTERE = f'/dists/{SUITE}/main/binary-amd64/'


class Relais(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        hote = self.headers.get('Host', '').split(':')[0]
        if hote not in AMONT:
            self.send_error(502, f'host not relayed: {hote}')
            return
        entetes = {'Host': hote, 'User-Agent': self.headers.get('User-Agent', '')}
        if PROXY:
            amont = http.client.HTTPConnection(PROXY[0], int(PROXY[1]), timeout=120)
            amont.request('GET', f'http://{hote}{self.path}', headers=entetes)
        else:
            amont = http.client.HTTPConnection(AMONT[hote], 80, timeout=120)
            amont.request('GET', self.path, headers=entetes)
        reponse = amont.getresponse()
        corps = reponse.read()
        if reponse.status == 200 and ALTERE in self.path and corps:
            corps = bytes([corps[0] ^ 0xFF]) + corps[1:]
            print(f'miroir : servi altéré http://{hote}{self.path}', file=sys.stderr, flush=True)
        self.send_response(reponse.status)
        for entete in ('Content-Type', 'Last-Modified'):
            if reponse.getheader(entete):
                self.send_header(entete, reponse.getheader(entete))
        self.send_header('Content-Length', str(len(corps)))
        self.end_headers()
        self.wfile.write(corps)

    def log_message(self, *args):
        pass


http.server.ThreadingHTTPServer(('127.0.0.1', 80), Relais).serve_forever()
