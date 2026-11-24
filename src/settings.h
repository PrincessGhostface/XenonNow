#pragma once
#include <string>

// Stream settings, kept in game:\settings.txt as name=value lines
struct Settings {
	bool hd;            // 1280x720 instead of 960x544
	bool deblocking;    // H.264 deblocking filter: smoother picture, slower decoding
	int fps;            // 30, or 60 (only in settings.txt: the console can't decode 60 fps yet)
	int maxKbps;        // the most bandwidth the stream may use
};

// The saved settings, or the defaults for anything missing
Settings SettingsLoad();
bool SettingsSave(const Settings& settings);

// The choices for maxKbps, in the order the settings screen steps through them
extern const int BITRATE_CHOICES[];
extern const int BITRATE_CHOICE_COUNT;
