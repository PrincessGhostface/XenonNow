r"""Prints XenonNow's log lines, which the console broadcasts over UDP to port 47555, and appends them to a file.

  python tools\loglisten.py [build\console.log]

Windows may ask to let Python through the firewall the first time. The console also writes game:\XenonNow.log.
"""
import os
import socket
import sys

path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build", "console.log")
os.makedirs(os.path.dirname(path), exist_ok=True)
sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
sock.bind(("", 47555))
print("listening on UDP 47555, logging to", path, flush=True)
with open(path, "a", encoding="utf-8") as log:
    while True:
        data, sender = sock.recvfrom(2048)
        line = data.decode("utf-8", "replace")
        print(line, flush=True)
        log.write(line + "\n")
        log.flush()
