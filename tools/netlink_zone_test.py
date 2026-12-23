#!/usr/bin/env python3
"""NetLink Zone test server: finds out how the Saturn's NetLink browser joins a lobby chat.

Serves the lobby pages the NetLink games load from www.sega.com (send that name here with the bridge's
dns_override) and a minimal IRC server, and logs everything the Saturn sends to both. The test page offers
several pwchat:// link formats; the IRC log shows which one the browser understands.

    sudo python3 tools/netlink_zone_test.py            # port 80 needs root
    sudo python3 tools/netlink_zone_test.py --ip 192.168.1.119 --irc-port 6667

Standard library only. shortcut: a test tool for one LAN, not a public server: no flood or abuse limits.
"""
import argparse
import html
import socket
import socketserver
import threading
import time
from collections import defaultdict
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

lock = threading.Lock()


def log(msg):
    with lock:
        print(time.strftime('%H:%M:%S'), msg, flush=True)


def lobby_page(game, ip, irc_port):
    room = '#' + game
    links = [
        (f'pwchat://{ip}:{irc_port}/{room}', 'server:port/#room'),
        (f'pwchat://{ip}:{irc_port}/%23{game}', 'server:port/%23room'),
        (f'pwchat://{ip}:{irc_port}/{game}', 'server:port/room'),
        (f'pwchat://{ip}:{irc_port}', 'server:port only'),
        (f'pwchat://{ip}/{room}', 'server/#room, default port'),
        (f'pwchat://{room}', '#room only (server from the browser settings)'),
        (f'pwchat://{game}', 'room only'),
    ]
    items = ''.join(f'<LI><A HREF="{html.escape(u)}">{chr(65 + i)}: {html.escape(why)}</A><BR>'
                    f'<FONT SIZE=2>{html.escape(u)}</FONT>\n' for i, (u, why) in enumerate(links))
    return f'''<HTML><HEAD><TITLE>NetLink Zone test</TITLE></HEAD>
<BODY BGCOLOR="#000040" TEXT="#FFFFFF" LINK="#FFFF00" VLINK="#FFCC00">
<CENTER><FONT SIZE=6>NetLink Zone test: {html.escape(game)}</FONT></CENTER>
<P>Try each link, then come back here. The PC running the test server logs what the Saturn does.</P>
<OL>
{items}</OL>
<P>Game launch links, as in the browser's own chat page:</P>
<UL>
<LI><A HREF="file://xs028000.exe" mpathlaunch="7">H: Dial (mpathlaunch 7)</A>
<LI><A HREF="file://xs028000.exe" mpathlaunch="8">I: Wait (mpathlaunch 8)</A>
<LI><A HREF="file://netlink.htm">Back to the game's NetLink menu</A>
</UL>
</BODY></HTML>
'''


def http_handler(ip, irc_port):
    class Lobby(BaseHTTPRequestHandler):
        protocol_version = 'HTTP/1.0'

        def do_GET(self):
            log(f'HTTP {self.client_address[0]} GET {self.path} Host={self.headers.get("Host")} '
                f'UA={self.headers.get("User-Agent")!r}')
            parts = self.path.split('?')[0].strip('/').split('/')
            if len(parts) >= 3 and parts[:2] == ['netlink', 'lobby']:
                body = lobby_page(parts[2], ip, irc_port).encode()
                self.send_response(200)
                self.send_header('Content-Type', 'text/html')
            else:
                body = b'<HTML><BODY>Not found on the NetLink Zone test server</BODY></HTML>'
                self.send_response(404)
                self.send_header('Content-Type', 'text/html')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        do_POST = do_GET

        def log_message(self, *args):  # logged in do_GET
            pass

    return Lobby


class Irc(socketserver.StreamRequestHandler):
    """Just enough IRC for a lobby: register, join channels, talk; every line in and out is logged."""
    server_name = 'netlink.test'
    clients = set()
    channels = defaultdict(set)

    def send(self, line):
        log(f'IRC {self.peer} < {line}')
        try:
            self.wfile.write(line.encode('latin1', 'replace') + b'\r\n')
        except OSError:
            pass

    def to_channel(self, channel, line, skip_self=False):
        with lock:
            members = list(self.channels.get(channel, ()))
        for c in members:
            if not (skip_self and c is self):
                c.send(line)

    def handle(self):
        self.peer = '%s:%d' % self.client_address
        self.nick, self.user, self.welcomed = '*', None, False
        log(f'IRC {self.peer} connected')
        with lock:
            self.clients.add(self)
        try:
            for raw in self.rfile:
                line = raw.rstrip(b'\r\n').decode('latin1')
                log(f'IRC {self.peer} > {line!r}')
                self.command(line)
        except OSError:
            pass
        finally:
            with lock:
                self.clients.discard(self)
                left = [ch for ch, m in self.channels.items() if self in m]
                for ch in left:
                    self.channels[ch].discard(self)
            for ch in left:
                self.to_channel(ch, f':{self.nick}!saturn@netlink QUIT :gone')
            log(f'IRC {self.peer} disconnected')

    def command(self, line):
        if line.startswith(':'):  # optional prefix
            line = line.partition(' ')[2]
        cmd, _, rest = line.partition(' ')
        cmd = cmd.upper()
        args, _, trailing = rest.partition(' :')
        args = args.split()
        me = f':{self.nick}!saturn@netlink'
        if cmd == 'NICK' and (args or trailing):
            self.nick = (args or [trailing])[0]
        elif cmd == 'USER':
            self.user = args[0] if args else 'saturn'
        elif cmd == 'PING':
            self.send(f':{self.server_name} PONG {self.server_name} :{trailing or (args or [""])[0]}')
        elif cmd == 'JOIN':
            for ch in (args[0] if args else trailing).split(','):
                with lock:
                    self.channels[ch].add(self)
                    names = ' '.join(c.nick for c in self.channels[ch])
                self.to_channel(ch, f'{me} JOIN :{ch}')
                self.send(f':{self.server_name} 332 {self.nick} {ch} :NetLink Zone test room')
                self.send(f':{self.server_name} 353 {self.nick} = {ch} :{names}')
                self.send(f':{self.server_name} 366 {self.nick} {ch} :End of NAMES list')
        elif cmd == 'PART' and args:
            for ch in args[0].split(','):
                self.to_channel(ch, f'{me} PART {ch}')
                with lock:
                    self.channels[ch].discard(self)
        elif cmd in ('PRIVMSG', 'NOTICE') and args:
            target = args[0]
            if target.startswith(('#', '&')):
                self.to_channel(target, f'{me} {cmd} {target} :{trailing}', skip_self=True)
            else:
                with lock:
                    dest = [c for c in self.clients if c.nick == target]
                for c in dest:
                    c.send(f'{me} {cmd} {target} :{trailing}')
        elif cmd == 'MODE' and args:
            self.send(f':{self.server_name} 324 {self.nick} {args[0]} +')
        elif cmd == 'QUIT':
            raise OSError
        if not self.welcomed and self.user and self.nick != '*':
            self.welcomed = True
            for num, text in (('001', f'Welcome to the NetLink Zone test, {self.nick}'),
                              ('002', f'Your host is {self.server_name}'), ('003', 'This server was created today'),
                              ('375', '- NetLink Zone test -'), ('372', '- Every line is logged on the PC.'),
                              ('376', 'End of MOTD')):
                self.send(f':{self.server_name} {num} {self.nick} :{text}')


def lan_ip():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect(('192.0.2.1', 9))  # no packet is sent: only picks the interface towards the LAN
        return s.getsockname()[0]


def main():
    p = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--ip', default=None, help="this PC's LAN address, put in the test links (default: found)")
    p.add_argument('--http-port', type=int, default=80)
    p.add_argument('--irc-port', type=int, default=6667)
    a = p.parse_args()
    ip = a.ip or lan_ip()
    socketserver.ThreadingTCPServer.allow_reuse_address = True
    socketserver.ThreadingTCPServer.daemon_threads = True
    irc = socketserver.ThreadingTCPServer(('0.0.0.0', a.irc_port), Irc)
    web = ThreadingHTTPServer(('0.0.0.0', a.http_port), http_handler(ip, a.irc_port))
    threading.Thread(target=irc.serve_forever, daemon=True).start()
    log(f'Lobby pages on http://{ip}:{a.http_port}/netlink/lobby/<game>/index.html, IRC on {ip}:{a.irc_port}')
    log(f'Bridge config.json: "dns_override": ["www.sega.com={ip}"]')
    try:
        web.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == '__main__':
    main()
