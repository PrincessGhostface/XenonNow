# gfn360

An unofficial GeForce NOW client for the Xbox 360 (BadUpdate / RGH, dashboard XEX). Work in progress: it signs in,
starts a session, shows the game's video on the TV and sends your controller to the game. There is no sound yet.

Not affiliated with NVIDIA. You need your own NVIDIA account. NVIDIA's terms of use don't allow unofficial clients,
so use a spare account.

- `docs/FEASIBILITY.md`: how GeForce NOW works, what the 360 can do, the plan and milestones
- `tools/gfnproto.py`: PC prototype of milestone 1 (sign-in, session, signalling offer), Python standard library only

Tokens and session dumps go to `secrets/` and `build/`, which git ignores. On the console the login is saved as
`tokens.json` next to the XEX.

## Status

| Milestone | State |
|---|---|
| 1. Sign-in, session, signalling offer | works on the console |
| 2. ICE, DTLS-SRTP, decrypted H.264 | works on the console |
| 3. Decoding and showing the video | works on the console, about 22 ms per 720p frame |
| 4. Sound (Opus) | to do |
| 5. Controller input (data channel) | works on the console |
| 6. An app around it (game list, settings) | to do |

## Building

Needs the Xbox 360 SDK (`XDK`, default `D:\XDK\full\XDK`), Python 3 and git.

```
tools\fetch_deps.cmd
python -I tools\build_ffmpeg.py
build.cmd
```

Output: `build\gfn360.xex`. During a stream Back goes to the game; Back + Start together quits. Copy it to the console as `gfn360\default.xex` and launch it from the dashboard or
XeXMenu. `python -I tools\loglisten.py` on the PC shows the console's log, and `tools\xbdm.py` copies and launches
builds over the network on consoles running xbdm.

Optional files next to `default.xex`: `hd.txt` streams at 1280x720 instead of 960x544, `fastdecode.txt` skips H.264 deblocking (faster, a little blocky), and
`decodethreads.txt` containing `1` decodes on one thread instead of two. On a stock console one thread is too slow
for 30 fps.

## Third-party code

- mbedTLS 2.28.10 (Apache-2.0), with `tools/mbedtls-2.28.10-c89.patch` for the SDK's C89 compiler
- FFmpeg 1.2 from XBMC-360 (LGPL-2.1), only the H.264 decoder is used
- pthreads-win32, Xbox port (LGPL-2.1), from the same XBMC-360 folder
- Protocol details follow OpenNOW-vita (MPL-2.0)
