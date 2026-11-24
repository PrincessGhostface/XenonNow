#include "settings.h"
#include "platform.h"
#include <stdlib.h>
#include <stdio.h>

const int BITRATE_CHOICES[] = { 1000, 2000, 3000, 5000, 8000, 12000, 15000 };
const int BITRATE_CHOICE_COUNT = sizeof(BITRATE_CHOICES) / sizeof(BITRATE_CHOICES[0]);

namespace {

const char* PATH = "game:\\settings.txt";

// The value after "name=" on its own line, or empty
std::string Value(const std::string& text, const char* name) {
	std::string key = std::string(name) + "=";
	size_t at = 0;
	while (at < text.size()) {
		size_t end = text.find('\n', at);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(at, end - at);
		while (!line.empty() && (line[line.size() - 1] == '\r' || line[line.size() - 1] == ' '))
			line.erase(line.size() - 1);
		if (line.compare(0, key.size(), key) == 0)
			return line.substr(key.size());
		at = end + 1;
	}
	return std::string();
}

}  // namespace

Settings SettingsLoad() {
	Settings s;
	// Before the settings screen these were files next to default.xex
	std::string flag;
	s.hd = ReadFileString("game:\\hd.txt", flag);
	s.deblocking = !ReadFileString("game:\\fastdecode.txt", flag);
	s.maxKbps = 8000;
	s.fps = 30;
	std::string text;
	if (!ReadFileString(PATH, text))
		return s;
	std::string value = Value(text, "resolution");
	if (!value.empty())
		s.hd = value == "1280x720";
	value = Value(text, "deblocking");
	if (!value.empty())
		s.deblocking = value != "off";
	value = Value(text, "fps");
	if (value == "60")
		s.fps = 60;
	value = Value(text, "max_kbps");
	int kbps = atoi(value.c_str());
	for (int i = 0; i < BITRATE_CHOICE_COUNT; i++)
		if (kbps == BITRATE_CHOICES[i])
			s.maxKbps = kbps;
	return s;
}

bool SettingsSave(const Settings& s) {
	char text[160];
	_snprintf(text, sizeof(text), "resolution=%s\r\ndeblocking=%s\r\nfps=%d\r\nmax_kbps=%d\r\n",
		s.hd ? "1280x720" : "960x544", s.deblocking ? "on" : "off", s.fps, s.maxKbps);
	text[sizeof(text) - 1] = 0;
	return WriteFileString(PATH, text);
}
