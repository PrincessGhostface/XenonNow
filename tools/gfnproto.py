"""PC prototype of XenonNow milestone 1, standard library only: sign in, create a GeForce NOW session, wait through
the queue, connect the NVST signalling WebSocket, report the SDP offer and end the session again.

Protocol details follow OpenNOW-vita (MPL-2.0, src/gfn/*.rs), see docs/FEASIBILITY.md.

  python tools\\gfnproto.py login                 device code sign-in, tokens go to secrets\\tokens.json
  python tools\\gfnproto.py games <search>        find app ids
  python tools\\gfnproto.py session <app id>      session + signalling offer, then ends the session
  python tools\\gfnproto.py stop                  end every active session of this account

Tokens are never printed. secrets\\ and build\\ are git ignored.
"""
import base64
import json
import os
import socket
import ssl
import struct
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import uuid

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SECRETS = os.path.join(ROOT, "secrets")
BUILD = os.path.join(ROOT, "build")
TOKENS = os.path.join(SECRETS, "tokens.json")
DEVICE_ID = os.path.join(SECRETS, "device_id.txt")

# NVIDIA's login client and identity provider, as used by the open clients
LOGIN_CLIENT_ID = "q61ddeJrVt7O90Nl-P-N7I36yctih4Ml6FyXLrb6j-U"
IDP_ID = "PDiAhv2kJTFeQ7WOPqiQ2tRZ7lGhR2X11dXvM4TZSxg"
SCOPE = "openid consent email tk_client age"
DISPLAY_NAME = "XenonNow (Xbox 360)"
LOGIN_UA = "Mozilla/5.0 (X11; Linux x86_64; Steam Deck) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/128.0.0.0 Safari/537.36"

CLIENT_ID = "ec7e38d4-03af-4b58-b131-cfb0495903ab"
CLIENT_VERSION = "2.0.89.154"
UA = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/152.0.0.0 Safari/537.36"
SIGNALING_UA = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36"
ORIGIN = "https://play.geforcenow.com"
CLOUDMATCH = "https://prod.cloudmatchbeta.nvidiagrid.net"
GRAPHQL = "https://games.geforce.com/graphql"


def log(text):
    print(time.strftime("%H:%M:%S"), text, flush=True)


def device_id():
    os.makedirs(SECRETS, exist_ok=True)
    if os.path.exists(DEVICE_ID):
        return open(DEVICE_ID).read().strip()
    value = os.urandom(16).hex()
    open(DEVICE_ID, "w").write(value)
    return value


def request(method, url, headers, body=None, form=None):
    """Returns (status, parsed json or text)."""
    data = None
    headers = dict(headers)
    if form is not None:
        data = urllib.parse.urlencode(form).encode()
        headers["Content-Type"] = "application/x-www-form-urlencoded"
    elif body is not None:
        data = json.dumps(body).encode()
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=20) as resp:
            status, raw = resp.status, resp.read()
    except urllib.error.HTTPError as error:
        status, raw = error.code, error.read()
    text = raw.decode("utf-8", "replace")
    try:
        return status, json.loads(text)
    except ValueError:
        return status, text


# --- sign in

def login():
    headers = {
        "Accept": "application/json, text/plain, */*", "Origin": ORIGIN, "Referer": ORIGIN + "/",
        "User-Agent": LOGIN_UA, "x-device-id": device_id(), "nv-client-id": LOGIN_CLIENT_ID,
        "nv-client-streamer": "WEBRTC", "nv-client-type": "BROWSER", "nv-client-platform-name": "browser",
        "nv-browser-type": "CHROME", "nv-device-os": "STEAMOS", "nv-device-type": "CONSOLE",
        "nv-device-model": "STEAMDECK", "nv-device-make": "VALVE",
    }
    status, auth = request("POST", "https://login.nvidia.com/device/authorize", headers, form={
        "client_id": LOGIN_CLIENT_ID, "scope": SCOPE, "device_id": device_id(),
        "display_name": DISPLAY_NAME, "idp_id": IDP_ID})
    if status != 200 or not isinstance(auth, dict):
        raise SystemExit("device authorize failed: HTTP %d %s" % (status, str(auth)[:300]))

    print()
    print("  Open on your phone:", auth.get("verification_uri_complete") or auth.get("verification_uri"))
    print("  Code:", auth.get("user_code"))
    print()
    interval = max(1, auth.get("interval", 5))
    deadline = time.time() + auth.get("expires_in", 600)
    poll_headers = {"Accept": "application/json, text/plain, */*", "Origin": ORIGIN, "Referer": ORIGIN + "/", "User-Agent": LOGIN_UA}
    while time.time() < deadline:
        time.sleep(interval)
        status, reply = request("POST", "https://login.nvidia.com/token", poll_headers, form={
            "grant_type": "urn:ietf:params:oauth:grant-type:device_code",
            "device_code": auth["device_code"], "client_id": LOGIN_CLIENT_ID})
        if status == 200 and isinstance(reply, dict) and "access_token" in reply:
            tokens = {k: reply.get(k) for k in ("access_token", "refresh_token", "id_token", "client_token")}
            tokens["expires_at"] = int(time.time()) + int(reply.get("expires_in") or 86400)
            if not tokens["client_token"]:
                status, ct = request("GET", "https://login.nvidia.com/client_token",
                                     dict(poll_headers, Authorization="Bearer " + tokens["access_token"]))
                if status == 200 and isinstance(ct, dict):
                    tokens["client_token"] = ct.get("client_token")
            os.makedirs(SECRETS, exist_ok=True)
            with open(TOKENS, "w") as f:
                json.dump(tokens, f)
            log("signed in, tokens saved (expire in %d h), client token: %s" % (
                (tokens["expires_at"] - time.time()) // 3600, "yes" if tokens["client_token"] else "no"))
            return
        error = reply.get("error") if isinstance(reply, dict) else None
        if error == "slow_down":
            interval += 5
        elif error not in (None, "authorization_pending"):
            raise SystemExit("sign-in failed: %s" % error)
    raise SystemExit("the code expired, run login again")


def jwt_subject(token):
    payload = token.split(".")[1]
    return json.loads(base64.urlsafe_b64decode(payload + "=" * (-len(payload) % 4))).get("sub", "")


def refresh(tokens):
    """The access token only lasts an hour, the long-lived client token gets a new one."""
    headers = {"Accept": "application/json, text/plain, */*", "Origin": ORIGIN, "Referer": ORIGIN + "/", "User-Agent": LOGIN_UA}
    status, reply = request("POST", "https://login.nvidia.com/token", headers, form={
        "grant_type": "urn:ietf:params:oauth:grant-type:client_token", "client_token": tokens["client_token"],
        "client_id": LOGIN_CLIENT_ID, "sub": jwt_subject(tokens["id_token"] or tokens["access_token"])})
    if status != 200 or not isinstance(reply, dict) or "access_token" not in reply:
        raise SystemExit("token refresh failed (HTTP %d), run login again" % status)
    for key in ("access_token", "refresh_token", "id_token", "client_token"):
        if reply.get(key):
            tokens[key] = reply[key]
    tokens["expires_at"] = int(time.time()) + int(reply.get("expires_in") or 3600)
    with open(TOKENS, "w") as f:
        json.dump(tokens, f)
    log("tokens refreshed")
    return tokens


def jwt():
    if not os.path.exists(TOKENS):
        raise SystemExit("not signed in, run: python tools\\gfnproto.py login")
    tokens = json.load(open(TOKENS))
    if tokens["expires_at"] < time.time() + 600:
        if not tokens.get("client_token"):
            raise SystemExit("tokens expired, run login again")
        tokens = refresh(tokens)
    return "GFNJWT " + (tokens.get("id_token") or tokens["access_token"])


# --- catalog

def lcars_headers():
    return {"Accept": "application/json", "Authorization": jwt(), "nv-client-id": CLIENT_ID,
            "nv-client-type": "BROWSER", "nv-client-version": CLIENT_VERSION, "nv-client-streamer": "WEBRTC",
            "nv-device-os": "WINDOWS", "nv-device-type": "DESKTOP", "User-Agent": UA}


def vpc_id():
    status, info = request("GET", CLOUDMATCH + "/v2/serverInfo", lcars_headers())
    try:
        return info["requestStatus"]["serverId"]
    except (TypeError, KeyError):
        log("serverInfo gave no VPC id (HTTP %d), using GFN-PC" % status)
        return "GFN-PC"


def games(search):
    query = """query GetCatalogSearchApps($vpcId: String!, $locale: String!, $sortString: String!, $fetchCount: Int!,
      $cursor: String!, $searchString: String!, $filters: AppFilterFields!) {
      apps(vpcId: $vpcId, language: $locale, orderBy: $sortString, first: $fetchCount, after: $cursor,
           searchQuery: $searchString, filters: $filters) {
        items { id title variants { id appStore } }
      }
    }"""
    headers = {"Accept": "application/json, text/plain, */*", "Origin": ORIGIN, "Referer": ORIGIN + "/",
               "Authorization": jwt(), "nv-client-id": CLIENT_ID, "nv-client-type": "NATIVE",
               "nv-client-version": CLIENT_VERSION, "nv-client-streamer": "NVIDIA-CLASSIC", "nv-device-os": "WINDOWS",
               "nv-device-type": "DESKTOP", "nv-device-make": "UNKNOWN", "nv-device-model": "UNKNOWN",
               "nv-browser-type": "CHROME", "User-Agent": UA}
    status, reply = request("POST", GRAPHQL, headers, body={"query": query, "variables": {
        "vpcId": vpc_id(), "locale": "en_US", "sortString": "itemMetadata.relevance:DESC,sortName:ASC",
        "fetchCount": 20, "cursor": "", "searchString": search, "filters": {}}})
    if status != 200 or not isinstance(reply, dict) or reply.get("errors"):
        raise SystemExit("catalog search failed: HTTP %d %s" % (status, str(reply)[:400]))
    for item in reply["data"]["apps"]["items"]:
        ids = ", ".join("%s (%s)" % (v["id"], v.get("appStore")) for v in item["variants"])
        print("  %-40s %s" % (item["title"][:40], ids))


# --- cloudmatch

def cloudmatch_headers(client_id):
    return {"Accept": "application/json", "Authorization": jwt(), "Origin": ORIGIN, "Referer": ORIGIN + "/",
            "nv-browser-type": "CHROME", "nv-client-id": client_id, "nv-client-streamer": "WEBRTC",
            "nv-client-type": "BROWSER", "nv-client-version": CLIENT_VERSION, "nv-device-make": "UNKNOWN",
            "nv-device-model": "UNKNOWN", "nv-device-os": "WINDOWS", "nv-device-type": "DESKTOP",
            "x-device-id": device_id(), "User-Agent": UA}


def session_body(app_id, width, height, fps):
    metadata = [
        {"key": "SubSessionId", "value": str(uuid.uuid4())},
        {"key": "wssignaling", "value": "1"},
        {"key": "GSStreamerType", "value": "WebRTC"},
        {"key": "networkType", "value": "Unknown"},
        {"key": "ClientImeSupport", "value": "0"},
        {"key": "clientPhysicalResolution", "value": json.dumps({"horizontalPixels": width, "verticalPixels": height})},
        {"key": "surroundAudioInfo", "value": "2"},
    ]
    return {"sessionRequestData": {
        "appId": app_id, "internalTitle": None, "availableSupportedControllers": [], "networkTestSessionId": None,
        "parentSessionId": None, "clientIdentification": "GFN-PC", "deviceHashId": device_id(),
        "clientVersion": "30.0", "sdkVersion": "1.0", "streamerVersion": 1, "clientPlatformName": "browser",
        "clientRequestMonitorSettings": [{
            "monitorId": 0, "positionX": 0, "positionY": 0, "widthInPixels": width, "heightInPixels": height,
            "framesPerSecond": fps, "sdrHdrMode": 0, "displayData": {}, "hdr10PlusGamingData": None, "dpi": 0}],
        "useOps": True, "audioMode": 2, "metaData": metadata, "sdrHdrMode": 0, "clientDisplayHdrCapabilities": None,
        "surroundAudioInfo": 0, "remoteControllersBitmap": 0, "clientTimezoneOffset": 0, "enhancedStreamMode": 1,
        "appLaunchMode": 1, "secureRTSPSupported": False, "partnerCustomData": "", "accountLinked": True,
        "enablePersistingInGameSettings": False, "userAge": 26,
        "requestedStreamingFeatures": {
            "reflex": False, "bitDepth": 0, "cloudGsync": False, "enabledL4S": False, "supportedHidDevices": 0,
            "profile": 0, "fallbackToLogicalResolution": False, "chromaFormat": 0, "prefilterMode": 1,
            "prefilterSharpness": 50, "prefilterNoiseReduction": 0, "hudStreamingMode": 0},
    }}


def status_text(reply):
    rs = reply.get("requestStatus", {}) if isinstance(reply, dict) else {}
    return "%s %s" % (rs.get("statusCode"), rs.get("statusDescription"))


def delete_session(base, session_id, client_id):
    status, reply = request("DELETE", "%s/v2/session/%s" % (base, session_id), cloudmatch_headers(client_id))
    log("session %s ended: HTTP %d %s" % (session_id[:8], status, status_text(reply)))


def stop():
    client_id = str(uuid.uuid4())
    status, reply = request("GET", CLOUDMATCH + "/v2/session", cloudmatch_headers(client_id))
    sessions = reply.get("sessions") or [] if isinstance(reply, dict) else []
    log("%d active session(s)" % len(sessions))
    for s in sessions:
        delete_session(CLOUDMATCH, s["sessionId"], client_id)


def usage_of(conn):
    return conn.get("usage")


def signaling_target(session):
    """(host, port, path) of the NVST WebSocket, following OpenNOW's buildSignalingUrl."""
    conns = session.get("connectionInfo") or []
    conn14 = next((c for c in conns if usage_of(c) == 14), None)
    server_ip = (conn14 or {}).get("ip") or (session.get("sessionControlInfo") or {}).get("ip") or ""
    sig = next((c for c in conns if usage_of(c) == 14 and c.get("ip")), None) or next((c for c in conns if c.get("ip")), None)
    path = (sig or {}).get("resourcePath") or "/nvst/"
    if path.startswith(("rtsps://", "rtsp://", "wss://")):
        host = path.split("://", 1)[1].split("/", 1)[0].split(":")[0]
        if path.startswith("wss://"):
            rest = path.split("://", 1)[1]
            return host, 443, "/" + rest.split("/", 1)[1] if "/" in rest else "/"
        return host, 443, "/nvst/"
    if path.startswith("/"):
        return server_ip, 443, path
    return server_ip, 443, "/nvst/"


def session(app_id, width=1280, height=720, fps=30):
    client_id = str(uuid.uuid4())
    url = "%s/v2/session?keyboardLayout=us&languageCode=en_US" % CLOUDMATCH
    log("creating session for app %s at %dx%d %d fps" % (app_id, width, height, fps))
    status, reply = request("POST", url, dict(cloudmatch_headers(client_id), Connection="close"),
                            body=session_body(app_id, width, height, fps))
    if status != 200 or reply.get("requestStatus", {}).get("statusCode") != 1:
        raise SystemExit("create failed: HTTP %d %s\n%s" % (status, status_text(reply), str(reply)[:600]))
    session_id = reply["session"]["sessionId"]
    base = CLOUDMATCH
    log("session %s created" % session_id[:8])
    try:
        ready = None
        for attempt in range(900):
            status, reply = request("GET", "%s/v2/session/%s" % (base, session_id), cloudmatch_headers(client_id))
            s = reply.get("session") if isinstance(reply, dict) else None
            if status != 200 or not s:
                log("poll: HTTP %d %s" % (status, status_text(reply)))
                if status < 500:
                    return
                time.sleep(5)
                continue
            seat = s.get("seatSetupInfo") or {}
            ads = s.get("sessionAds")
            log("poll: status %s, queue %s, eta %s ms%s" % (s.get("status"), seat.get("queuePosition"),
                seat.get("seatSetupEta"), ", ADS %d" % len(ads) if ads else ""))
            if s.get("status") in (2, 3):
                ready = s
                break
            time.sleep(2)
        if not ready:
            log("never became ready")
            return
        os.makedirs(BUILD, exist_ok=True)
        with open(os.path.join(BUILD, "session-ready.json"), "w") as f:
            json.dump(ready, f, indent=1)
        log("ready: %sx%s %s fps, %d connection(s)" % (ready.get("width"), ready.get("height"), ready.get("fps"),
            len(ready.get("connectionInfo") or [])))
        for c in ready.get("connectionInfo") or []:
            log("  usage %s %s:%s %s" % (c.get("usage"), c.get("ip"), c.get("port"), c.get("resourcePath")))
        host, port, path = signaling_target(ready)
        offer = signaling_offer(host, port, path, session_id)
        if offer:
            with open(os.path.join(BUILD, "offer.sdp"), "w") as f:
                f.write(offer)
            summarize_sdp(offer)
    finally:
        delete_session(base, session_id, client_id)


# --- NVST signalling over a minimal WebSocket client (the same thing the console will need in C)

def ws_connect(host, port, path, protocol, verify):
    ctx = ssl.create_default_context()
    if not verify:
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE
    raw = socket.create_connection((host, port), timeout=10)
    sock = ctx.wrap_socket(raw, server_hostname=host)
    key = base64.b64encode(os.urandom(16)).decode()
    handshake = ("GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                 "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: %s\r\n"
                 "Origin: %s\r\nUser-Agent: %s\r\n\r\n") % (path, host, key, protocol, ORIGIN, SIGNALING_UA)
    sock.sendall(handshake.encode())
    response = b""
    while b"\r\n\r\n" not in response:
        chunk = sock.recv(4096)
        if not chunk:
            raise ConnectionError("closed during handshake")
        response += chunk
    head = response.split(b"\r\n\r\n", 1)[0].decode("latin-1")
    if " 101 " not in head.split("\r\n", 1)[0]:
        raise ConnectionError("handshake refused: " + head.split("\r\n", 1)[0])
    return sock


def ws_send(sock, text):
    payload = text.encode()
    header = bytearray([0x81])
    if len(payload) < 126:
        header.append(0x80 | len(payload))
    elif len(payload) < 65536:
        header += bytes([0x80 | 126]) + struct.pack(">H", len(payload))
    else:
        header += bytes([0x80 | 127]) + struct.pack(">Q", len(payload))
    mask = os.urandom(4)
    sock.sendall(bytes(header) + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(payload)))


def ws_recv_exact(sock, n):
    data = b""
    while len(data) < n:
        chunk = sock.recv(n - len(data))
        if not chunk:
            raise ConnectionError("socket closed")
        data += chunk
    return data


def ws_recv(sock):
    """Returns the next text message, None on close. Answers pings."""
    message = b""
    while True:
        b0, b1 = ws_recv_exact(sock, 2)
        opcode, length = b0 & 0x0F, b1 & 0x7F
        if length == 126:
            length = struct.unpack(">H", ws_recv_exact(sock, 2))[0]
        elif length == 127:
            length = struct.unpack(">Q", ws_recv_exact(sock, 8))[0]
        mask = ws_recv_exact(sock, 4) if b1 & 0x80 else None
        payload = ws_recv_exact(sock, length)
        if mask:
            payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        if opcode == 0x8:
            return None
        if opcode == 0x9:  # ping -> pong
            sock.sendall(bytes([0x8A, 0x80 | len(payload)]) + b"\0\0\0\0" + payload)
            continue
        if opcode in (0x0, 0x1, 0x2):
            message += payload
            if b0 & 0x80:
                return message.decode("utf-8", "replace")


def signaling_offer(host, port, path, session_id):
    peer_name = "peer-%d" % (int.from_bytes(os.urandom(8), "little") % 10_000_000_000)
    full_path = "%ssign_in?peer_id=%s&version=3.0&peer_role=1&pairing_id=%s" % (
        path if path.endswith("/") else path + "/", peer_name, session_id)
    protocol = "x-nv-sessionid." + session_id
    log("signalling: wss://%s:%d%s" % (host, port, full_path.split("?")[0]))
    try:
        sock = ws_connect(host, port, full_path, protocol, verify=True)
        log("signalling TLS certificate verified")
    except ssl.SSLCertVerificationError as error:
        log("signalling certificate does NOT verify (%s), retrying without verification" % error.verify_message)
        sock = ws_connect(host, port, full_path, protocol, verify=False)
    sock.settimeout(30)
    ack = [0]

    def send(obj):
        ws_send(sock, json.dumps(obj))

    ack[0] += 1
    send({"ackid": ack[0], "peer_info": {"browser": "Chrome", "browserVersion": "131", "connected": True, "id": 0,
          "name": peer_name, "peerRole": 1, "resolution": "1280x720", "version": 2}})
    deadline = time.time() + 60
    try:
        while time.time() < deadline:
            text = ws_recv(sock)
            if text is None:
                log("signalling closed by the rig")
                return None
            try:
                msg = json.loads(text)
            except ValueError:
                log("non-JSON signalling message: %r" % text[:100])
                continue
            if "ackid" in msg and not (msg.get("peer_info") or {}).get("name") == peer_name:
                send({"ack": msg["ackid"]})
            if "hb" in msg:
                send({"hb": 1})
                continue
            if msg.get("error"):
                log("signalling error: %s" % msg["error"])
                return None
            peer_msg = msg.get("peer_msg")
            if not peer_msg:
                log("signalling: %s" % ", ".join(sorted(msg.keys())))
                continue
            inner = (peer_msg.get("msg") or "").strip()
            try:
                payload = json.loads(inner)
            except ValueError:
                log("peer message: %r" % inner[:60])
                continue
            if payload.get("type") == "offer":
                log("got SDP offer, %d bytes" % len(payload.get("sdp", "")))
                return payload["sdp"]
            log("peer message keys: %s" % ", ".join(sorted(payload.keys())))
        log("no offer within 60 s")
        return None
    finally:
        try:
            sock.close()
        except OSError:
            pass


def summarize_sdp(sdp):
    for line in sdp.splitlines():
        if line.startswith(("m=", "a=rtpmap", "a=fmtp", "a=setup", "a=ice-lite", "a=sctp", "a=group")):
            print("   ", line[:150])
    print("    candidates:", sum(1 for l in sdp.splitlines() if l.startswith("a=candidate")))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    cmd = sys.argv[1]
    if cmd == "login":
        login()
    elif cmd == "games":
        games(" ".join(sys.argv[2:]))
    elif cmd == "session":
        session(sys.argv[2], fps=int(sys.argv[3]) if len(sys.argv) > 3 else 30)
    elif cmd == "stop":
        stop()
    else:
        raise SystemExit(__doc__)
