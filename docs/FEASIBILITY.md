# XenonNow: GeForce NOW on the Xbox 360, feasibility study and plan

Status: research only, no code yet. Written 2026-11-22.

## Verdict

Feasible, with one big unknown. Every piece has been shown to work on the 360 by someone already, just never all
together for GeForce NOW:

| Piece | Proven by | Notes |
|---|---|---|
| GFN sign-in, session setup, signalling, input format | OpenNOW-vita (native PS Vita client, Rust, MPL-2.0) | Vita is weaker than the 360 but has a hardware H.264 decoder |
| WebRTC (ICE, DTLS-SRTP, SCTP data channels) on the 360 | orbita (xCloud client, libxenon ELF, GPL-3.0) | libpeer + usrsctp + libsrtp + mbedTLS ported to xenon-gcc |
| 720p H.264 software decode on Xenon | orbita (~16 ms/frame light scenes, VMX128 kernels), Xenonlight (720p30 sweet spot) | No hardware H.264 decoder on the 360 |
| All of the above as a dashboard XEX built with the XDK | Xenonlight's XDK build (Moonlight client) | FFmpeg 1.2 as C89, VMX kernels, GPU deblocking, mbedTLS 2.16, Opus, XAudio2, XInput, Winsock/XNet |

Confirmed on the target console (2026-11-22): orbita's XEX, launched from XeXMenu on this BadUpdate 17559 setup,
streams xCloud with hiddriver's controllers. A WebRTC streaming XEX with XInput input works on exactly this setup.
orbita's XEX source isn't public though, only its older ELF line.

PC prototype result (2026-11-22, `tools/gfnproto.py`, paid account): sign-in, catalog search, CloudMatch session
(Fortnite, no queue since the account is paid, rig ready in 14 s), NVST signalling and the SDP offer all work, and the session ends cleanly.
What the offer shows:
- The signalling host is a hostname (`185-136-69-135.cloudmatchbeta.nvidiagrid.net`) with a certificate that
  verifies, so the console can do proper TLS verification with mbedTLS.
- **H.264 Constrained Baseline (`profile-level-id=42e01f`) and Baseline (`42001f`) are offered.** Baseline has no
  CABAC and no B-frames, the cheapest H.264 there is to decode. That's very good news for the Xenon CPU. AV1 and
  H.265 are offered too, but we answer with H.264 only.
- ICE-lite, everything bundled on one UDP port (47998), DTLS `actpass` (we're the DTLS client), no candidates in the
  offer itself (the rig address comes from the session's `connectionInfo`, as in OpenNOW-vita).
- Audio: Opus 48 kHz stereo, optionally wrapped in RED. FlexFEC-03 and RTX are offered for video loss recovery.
- Input: one SCTP association (`webrtc-datachannel`, port 5000) carries the data channels.
- The access token lasts one hour. The long-lived client token renews it (`grant_type=…:client_token` + `sub`).

The big unknown is getting a WebRTC stack (ICE, DTLS-SRTP, SCTP) through the XDK's C89 compiler. orbita only did it
on libxenon (gcc). That's the first thing to de-risk after the network basics.

## 1. How a GFN session works

Source: OpenNOW-vita (`D:\ext\OpenNOW-vita`, `src/gfn/*.rs`), plus OpenNOW issues and PRs. None of it is official
NVIDIA documentation, and NVIDIA changed which streamer it hands out as recently as 2026-10-27.

1. **Sign in** (OAuth device code, like orbita's microsoft.com/link):
   `POST https://login.nvidia.com/device/authorize` → show the code and QR, the user approves on a phone, poll
   `POST https://login.nvidia.com/token` (`grant_type=urn:ietf:params:oauth:grant-type:device_code`). Then
   `GET https://login.nvidia.com/client_token` gives a long-lived client token used to refresh. Tokens: access
   (~24 h), refresh, `id_token` (JWT), client token. CloudMatch takes `Authorization: GFNJWT <id_token>`.
2. **Membership / catalog:** `mes.geforcenow.com/v4/subscriptions` (tier decides the session length: free 1 h,
   paid 6–8 h). The catalog comes from separate GraphQL endpoints (not studied yet).
3. **Session (CloudMatch):** `POST https://prod.cloudmatchbeta.nvidiagrid.net/v2/session` with a JSON body
   (app id, `clientRequestMonitorSettings` width/height/fps, `codec` forced to `H264`, `GSStreamerType: WebRTC`),
   then poll `GET /v2/session/{id}` every 2 s through the queue (free tier queues and shows ads, which have to be
   acknowledged with `PUT`). The headers decide the streamer: `nv-client-type: BROWSER` +
   `nv-client-streamer: WEBRTC` gets a WebRTC rig, while the "native" identity now gets a classic RTSP-only rig.
4. **Signalling:** WebSocket over TLS to the rig, `wss://<rig>:443/nvst/sign_in?peer_id=…&version=3.0&peer_role=1&pairing_id=<session>`,
   subprotocol `x-nv-sessionid.<session>`, `Origin: https://play.geforcenow.com`. The rig sends an SDP offer, the
   client answers, with trickle ICE. NVIDIA's side is ICE-lite.
5. **Media:** WebRTC. H.264 video over SRTP (we choose the resolution and fps), Opus audio (with RED redundancy),
   NACK/PLI for loss. No FEC found.
6. **Input:** SCTP data channels `input_channel_v1` and `input_channel_partially_reliable`. A gamepad packet is
   26 bytes inside a small header: buttons as an XInput-style bitmask, triggers, four `i16` stick axes, timestamp.
   This maps almost 1:1 onto `XINPUT_GAMEPAD`. Plus a heartbeat every 2 s and a version handshake.

Other open clients worth reading later: OpenNOW (desktop, the original), OpenNOW-PS5, OpenNOW-Switch, Opennow-web.

## 2. What the 360 can do

- **H.264:** software only. orbita measured ~16 ms/frame on light 720p scenes with VMX128 kernels (pure C was
  ~28 ms). Xenonlight calls 720p30 at 5–8 Mbps the sweet spot, gets ~2× faster decoding at 854×480, and lets the GPU
  do deblocking. **720p30 is realistic, 720p60 is a stretch goal.** GFN lets the client ask for resolution and fps.
- **TLS:** mbedTLS works. Xenonlight's XDK build uses mbedTLS 2.16 (the last C89 release, TLS 1.2 only). NVIDIA's
  endpoints need checking for TLS 1.2 support, which is very likely. DTLS 1.2 is what WebRTC needs anyway.
- **Networking on BadUpdate 17559:** the XDK's Winsock/XNet works for homebrew XEXs on a hacked kernel (Xenonlight,
  and orbita's XEX, which you ran on this console). liveblock only blocks Microsoft DNS, so NVIDIA's domains resolve.
  UDP for WebRTC is outbound from behind NAT, which is fine for ICE-lite.
- **Display/audio:** D3D9 YUV→RGB shader present and XAudio2. Both are already in Xenonlight's XDK layer.
- **Memory/CPU:** 6 hardware threads. Decode on 3–4 of them (slice/frame threads), network on one, UI/audio on one.

## 3. Controller input

An XDK XEX reads controllers through `XInputGetState`, so **every controller hiddriver supports works
automatically**: your DS4, the Series pad and generic HID pads. Rumble too, through `XInputSetState`, if GFN sends
rumble on a data channel (to check). That's a real advantage over orbita's ELF, which has its own USB stack and
only supports 360 and Series pads.

## 4. Legal, terms of service, accounts

- **NVIDIA's terms forbid reverse engineering, modifying or making derivative works of GFN**, and let NVIDIA suspend
  accounts at its discretion. Every open client (OpenNOW and its ports) breaks this in the same way. I found no
  reports of bans, but that's no guarantee. **Use a separate free NVIDIA account for development**, not one with a
  paid membership you care about.
- The open clients present themselves as a browser or Steam Deck, including a borrowed OAuth client id. We'd have
  to do the same, which is part of the same terms of service risk.
- **Tokens:** the refresh/client token is effectively a login to the NVIDIA account, like orbita's TOKEN.TXT. Store
  it on the console's HDD rather than the stick, and treat it as sensitive.
- **Licenses:** OpenNOW-vita is MPL-2.0, orbita and Xenonlight are GPL-3.0, FFmpeg LGPL, mbedTLS Apache-2.0, libpeer
  MIT, usrsctp/libsrtp BSD. A GPL-3.0 project can use all of them. The XDK itself must never go into the repo or a
  release.
- Nothing here touches Xbox Live, so liveblock can stay on.

## 5. Architecture (proposed)

**A dashboard XEX built with the XDK** (the same toolchain as hiddriver's `build.cmd`), started from Aurora:

```
 ui/            menus, login code + QR, game list, queue screen        (D3D9)
 gfn/           auth (device code), cloudmatch, catalog, signalling     (portable C)
 net/           sockets (XNet), mbedTLS TLS 1.2, HTTP/1.1, WebSocket    (portable C + XDK shim)
 webrtc/        ICE-lite client, DTLS-SRTP, RTP/RTCP + NACK/PLI, SCTP    (libpeer/usrsctp/libsrtp port, or minimal own)
 media/         H.264 (FFmpeg 1.2 C89 + VMX, GPU deblock), Opus, A/V sync
 input/         XInput → GFN gamepad packets, rumble back to XInputSetState
 platform/xdk/  threads, timers, files, log over UDP
 host/          Windows build of gfn/, net/, webrtc/ for fast testing on the PC
```

The protocol code is written in portable C that also builds on Windows. Sign-in, CloudMatch and signalling can then
be tested on the PC in seconds, and the console only runs what's already been tested. Code from GPL/MPL projects is
ported with attribution, and each source gets recorded in a `THIRD_PARTY.md` like orbita's.

Alternative considered: fork orbita's libxenon ELF and swap xCloud signalling for GFN. That's fastest to a picture,
but it boots through XeLL (whether BadUpdate can launch XeLL needs checking), loses hiddriver controllers and Wi-Fi,
and inherits a large GPL codebase written for a different service. orbita's XEX, which does keep hiddriver
controllers, isn't open source, so it can't be forked. Its ELF code (WebRTC port, jitter buffer, VMX kernels) is
still the best reference for porting.

## 6. Milestones

1. **M1: console sign-in and a session offer (no video).** XEX with a text screen: device-code sign-in, token saved
   to HDD, create a CloudMatch session for one free game, wait through the queue, connect the NVST WebSocket and show
   "got SDP offer, N bytes". Proves TLS, auth, CloudMatch, WSS and the ToS-sensitive identity on the real console.
   Ends the session cleanly so no free-tier time is wasted.
2. **M2: WebRTC up.** ICE + DTLS-SRTP, count received H.264 frames and keyframes, send PLI. This is the XDK WebRTC risk.
3. **M3: picture.** Decode and show 720p30.
4. **M4: sound.** Opus via XAudio2, lip sync.
5. **M5: play.** SCTP data channels, gamepad packets from XInput, heartbeat, rumble if available.
6. **M6: usable app.** Catalog with covers, settings (resolution/fps/bitrate), quitting and resuming sessions.

## References

- OpenNOW-vita: https://github.com/OpenCloudGaming/OpenNOW-vita (clone in `D:\ext\OpenNOW-vita`)
- OpenNOW and ports: https://github.com/OpenCloudGaming/OpenNOW-PS5, https://github.com/OpenCloudGaming/Opennow-web
- Streamer selection change: https://github.com/OpenCloudGaming/OpenNOW-Switch/issues/47,
  https://github.com/OpenCloudGaming/OpenNOW-PS5/pull/28
- orbita: https://x360.pistatrack.com/, source https://github.com/hp0592553-cyber/orbita (clone in `D:\ext\orbita`)
- Xenonlight: https://github.com/roderick-neuhoff/Xenonlight (clone in `D:\ext\Xenonlight`, see `xdk/README.md`)
- XboxTLS (BearSSL, VS2010): https://github.com/JakobRangel/XboxTLS
- NVIDIA GFN terms: https://www.nvidia.com/en-us/about-nvidia/nvidia-geforce-now-for-pc-terms-of-use/
