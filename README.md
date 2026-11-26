# gfn360

An unofficial GeForce NOW client for the Xbox 360 (BadUpdate / RGH, dashboard XEX). Work in progress: it signs in,
lists your GeForce NOW library and the catalog, streams the game's video and sound, and sends your controller to the
game, or uses it as a mouse and keyboard.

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
| 3. Decoding and showing the video | works on the console, about 20 ms per 960x544 frame |
| 4. Sound (Opus) | works on the console |
| 5. Controller input (data channel) | works on the console, also as mouse and keyboard |
| 6. An app around it (game list, settings) | works on the console |

## Building

Needs the Xbox 360 SDK (`XDK`, default `D:\XDK\full\XDK`), Python 3 and git.

```
tools\fetch_deps.cmd
python -I tools\build_ffmpeg.py
python -I tools\build_opus.py
build.cmd
```

Output: `build\gfn360.xex`. Copy it to the console as `gfn360\default.xex` and launch it from the dashboard or
XeXMenu. `python -I tools\loglisten.py` on the PC shows the console's log, and `tools\xbdm.py` copies and launches
builds over the network on consoles running xbdm.

## Using it

- Game list: LB/RB switch between your library and all games, A plays, Y opens settings (resolution, deblocking,
  bitrate, sign out; saved as `settings.txt`), Back quits.
- In a game, Back + Start opens a menu: gamepad cursor (left stick moves the mouse, A/B/X click, d-pad arrow keys,
  Y keyboard), on-screen keyboard (A types, X backspace, Y space, LB shift, RB enter, B closes; its last rows have
  arrows, Home, End, Insert, Delete, Page Up/Down and F keys), exit game, back to
  game. Holding Back + Start for 3 seconds force-quits. After a game the app restarts into the list.
- On the console's Wi-Fi, a lower max bitrate (down to 1 Mbps) keeps the picture smoother; the server may also lower
  it to a quarter of the max when the connection struggles.
- Optional files next to `default.xex`: `decodethreads.txt` containing `1` decodes on one thread instead of two (too
  slow for 30 fps on a stock console), `novmx.txt` turns off the VMX decoder code, `record.txt` saves the first 20
  seconds of the next stream as `record.avc`, and `bench.txt` skips signing in and benchmarks the decoder on that
  recording (plain C against VMX, with a checksum of every picture).

## Decoder speed-ups

- `tools/xbmc360-h264-never-reorder.patch` hands each picture out as soon as it's decoded: the stream has no
  B-frames, and FFmpeg otherwise holds pictures back a frame or more.
- `vmx/` holds VMX128 versions of the decoder's hot spots, bit for bit the same as FFmpeg's C, hooked in by
  `tools/xbmc360-h264-vmx.patch`. VMX128 has no integer multiplies, so the filters use shifts and adds. So far: luma
  quarter-pixel and chroma eighth-pixel motion compensation, the deblocking filter, and memory prefetch for motion
  compensation. On a 1.35 Mbps Fortnite recording at 960x544, one thread went from 19.0 to 16.8 ms per picture;
  most of what's left is CABAC parsing and per-macroblock work in C. `bench.txt` runs the self-tests and timings.

## Third-party code

- mbedTLS 2.28.10 (Apache-2.0), with `tools/mbedtls-2.28.10-c89.patch` for the SDK's C89 compiler
- FFmpeg 1.2 from XBMC-360 (LGPL-2.1), only the H.264 decoder is used
- pthreads-win32, Xbox port (LGPL-2.1), from the same XBMC-360 folder
- libopus 1.5.2 (BSD-3), with `tools/opus-1.5.2-c89.patch`
- Protocol details follow OpenNOW-vita (MPL-2.0)
