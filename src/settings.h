#pragma once
#include <string>

// 1 shows the developer rows on the settings screen (Record next game, Decoder benchmark) and turns on the two-stick
// screenshot shortcut. Set it to 0 for a release
// build: the rows, the recording, the benchmark menu action and the screenshots all go away.
#ifndef GFN_DEVELOPER_OPTIONS
#define GFN_DEVELOPER_OPTIONS 1
#endif

// The H.264 deblocking filter smooths the edges between blocks but costs decoding time. Auto skips it while the decoder
// is behind and turns it back on once it has caught up.
enum Deblocking { DEBLOCK_OFF, DEBLOCK_ON, DEBLOCK_AUTO };

// Stream settings, kept in game:\settings.txt as name=value lines
struct Settings {
	bool hd;            // 1280x720 instead of 960x544
	int deblocking;     // a Deblocking value
	int fps;            // 30, or 60 (the console can't decode 60 fps fast enough yet)
	int maxKbps;        // the most bandwidth the stream may use
	int decodeThreads;  // FFmpeg decoder threads, 1-3: each one past the first adds a picture of delay but more speed
	bool record;        // developer option: keep the first 20 s of the next game's video in game:\record.avc
	bool checkUpdates;  // look for a newer release on GitHub at startup (updates still only install when chosen)
	bool detailedLog;   // network, decoder and input stats in the log every 5 seconds while streaming
};

// The saved settings, or the defaults for anything missing
Settings SettingsLoad();
bool SettingsSave(const Settings& settings);

// The choices for maxKbps, in the order the settings screen steps through them
extern const int BITRATE_CHOICES[];
extern const int BITRATE_CHOICE_COUNT;
