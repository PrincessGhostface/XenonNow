r"""Talks to the console's debug monitor (xbdm, TCP 730): list drives and folders, send or delete a file, launch an XEX.

  python -I tools\xbdm.py <console ip> drives
  python -I tools\xbdm.py <console ip> dir usb0:\Apps\XenonNow
  python -I tools\xbdm.py <console ip> put build\XenonNow.xex usb0:\Apps\XenonNow\default.xex
  python -I tools\xbdm.py <console ip> delete usb0:\Apps\XenonNow\fastdecode.txt
  python -I tools\xbdm.py <console ip> run usb0:\Apps\XenonNow\default.xex
"""
import os
import socket
import sys


class Xbdm:
    def __init__(self, host):
        self.sock = socket.create_connection((host, 730), timeout=10)
        self.buffer = b""
        greeting = self.line()
        if not greeting.startswith("201"):
            raise RuntimeError("unexpected greeting: " + greeting)

    def line(self):
        while b"\r\n" not in self.buffer:
            data = self.sock.recv(4096)
            if not data:
                raise RuntimeError("console closed the connection")
            self.buffer += data
        text, self.buffer = self.buffer.split(b"\r\n", 1)
        return text.decode("latin-1")

    def command(self, text):
        self.sock.sendall(text.encode("latin-1") + b"\r\n")
        reply = self.line()
        if reply.startswith("202"):
            lines = []
            while True:
                item = self.line()
                if item == ".":
                    return reply, lines
                lines.append(item)
        if not reply.startswith("20"):
            raise RuntimeError(text.split(" ")[0] + ": " + reply)
        return reply, []

    def send_file(self, local, remote):
        data = open(local, "rb").read()
        reply, _ = self.command('sendfile name="%s" length=0x%x' % (remote, len(data)))
        if not reply.startswith("204"):
            raise RuntimeError("sendfile: " + reply)
        self.sock.sendall(data)
        done = self.line()
        if not done.startswith("200"):
            raise RuntimeError("sendfile: " + done)
        return len(data)

    def get_file(self, remote, local):
        reply, _ = self.command('getfile name="%s"' % remote)
        if not reply.startswith("203"):
            raise RuntimeError("getfile: " + reply)
        while len(self.buffer) < 4:
            self.buffer += self.sock.recv(4096)
        size = int.from_bytes(self.buffer[:4], "little")
        data = self.buffer[4:]
        while len(data) < size:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise RuntimeError("console closed the connection")
            data += chunk
        self.buffer = data[size:]
        open(local, "wb").write(data[:size])
        return size


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    console = Xbdm(sys.argv[1])
    action = sys.argv[2]
    if action == "drives":
        for item in console.command("drivelist")[1]:
            print(item)
    elif action == "dir":
        for item in console.command('dirlist name="%s"' % sys.argv[3])[1]:
            print(item)
    elif action == "put":
        print("sent %d bytes to %s" % (console.send_file(sys.argv[3], sys.argv[4]), sys.argv[4]))
    elif action == "get":
        print("got %d bytes into %s" % (console.get_file(sys.argv[3], sys.argv[4]), sys.argv[4]))
    elif action == "delete":
        print(console.command('delete name="%s"' % sys.argv[3])[0])
    elif action == "run":
        title = sys.argv[3]
        folder = title.rsplit("\\", 1)[0]
        print(console.command('magicboot title="%s" directory="%s"' % (title, folder))[0])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
