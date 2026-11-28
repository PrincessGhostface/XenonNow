#include "update.h"
#include "platform.h"
#include "http.h"
#include "json.h"
#include "ui.h"
#include <mbedtls/sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

namespace {

const char* LATEST = "https://api.github.com/repos/PrincessGhostface/XenonNow/releases/latest";
// Release files only come from this repository's own downloads
const char* DOWNLOADS = "https://github.com/PrincessGhostface/XenonNow/releases/download/";
const char* CURRENT = "game:\\default.xex";
const char* NEW_FILE = "game:\\default.xex.new";
const char* OLD_FILE = "game:\\default.xex.old";
const unsigned MAX_XEX = 16 * 1024 * 1024;

CRITICAL_SECTION lock;
// Ready before anything asks, the UI included
struct LockInit { LockInit() { InitializeCriticalSection(&lock); } } lockInit;
volatile LONG started;
UpdateState state = UPDATE_IDLE;
std::string newer, assetUrl, assetDigest;
unsigned assetSize;
int shownPercent;

// "v0.1.12" or "0.1.12" as numbers; anything after the digits (a "-beta" suffix) is ignored
void ParseVersion(const std::string& text, int parts[3]) {
	parts[0] = parts[1] = parts[2] = 0;
	const char* p = text.c_str();
	if (*p == 'v' || *p == 'V')
		p++;
	for (int i = 0; i < 3 && *p >= '0' && *p <= '9'; i++) {
		parts[i] = atoi(p);
		while (*p >= '0' && *p <= '9')
			p++;
		if (*p != '.')
			break;
		p++;
	}
}

bool Newer(const std::string& latest, const std::string& current) {
	int a[3], b[3];
	ParseVersion(latest, a);
	ParseVersion(current, b);
	for (int i = 0; i < 3; i++)
		if (a[i] != b[i])
			return a[i] > b[i];
	return false;
}

bool EndsWith(const std::string& text, const char* suffix) {
	size_t n = strlen(suffix);
	if (text.size() < n)
		return false;
	for (size_t i = 0; i < n; i++)
		if (tolower((unsigned char)text[text.size() - n + i]) != suffix[i])
			return false;
	return true;
}

void SetState(UpdateState s) {
	EnterCriticalSection(&lock);
	state = s;
	LeaveCriticalSection(&lock);
}

std::vector<std::string> GitHubHeaders(const char* accept) {
	std::vector<std::string> headers;
	headers.push_back(std::string("Accept: ") + accept);
	headers.push_back("User-Agent: XenonNow/" XENONNOW_VERSION);
	return headers;
}

DWORD WINAPI Check(LPVOID) {
	// The latest full release: GitHub leaves drafts and pre-releases out of /latest
	HttpResponse response;
	std::string error;
	if (!HttpRequest("GET", LATEST, GitHubHeaders("application/vnd.github+json"), "", nullptr, response, error) ||
		response.status != 200) {
		Log("Update check: no answer (HTTP %d %s)", response.status, error.c_str());
		SetState(UPDATE_FAILED);
		return 0;
	}
	Json* reply = JsonParse(response.body);
	std::string tag = JsonString(reply, "tag_name");
	if (tag.empty() || tag.size() > 20) {
		JsonFree(reply);
		Log("Update check: no release tag in the reply");
		SetState(UPDATE_FAILED);
		return 0;
	}
	if (tag[0] == 'v' || tag[0] == 'V')
		tag.erase(0, 1);
	// The XEX the app installs; the zip is for copying by hand
	std::string url, digest;
	unsigned size = 0;
	const Json* assets = JsonGet(reply, "assets");
	for (const Json* a = assets ? assets->child : nullptr; a; a = a->next) {
		std::string name = JsonString(a, "name"), link = JsonString(a, "browser_download_url");
		if (EndsWith(name, ".xex") && link.compare(0, strlen(DOWNLOADS), DOWNLOADS) == 0) {
			url = link;
			digest = JsonString(a, "digest");
			size = (unsigned)JsonNumber(a, "size");
			break;
		}
	}
	JsonFree(reply);
	bool update = Newer(tag, XENONNOW_VERSION);
	Log("Update check: running %s, latest release %s%s%s", XENONNOW_VERSION, tag.c_str(),
		update ? ", update available" : "", update && url.empty() ? " (no XEX to install)" : "");
	EnterCriticalSection(&lock);
	if (update) {
		newer = tag;
		assetUrl = url;
		assetDigest = digest;
		assetSize = size;
	}
	state = update ? UPDATE_AVAILABLE : UPDATE_CURRENT;
	LeaveCriticalSection(&lock);
	return 0;
}

void Progress(size_t received) {
	if (!assetSize)
		return;
	int percent = (int)(received * 100.0 / assetSize);
	if (percent > 100)
		percent = 100;
	if (percent == shownPercent)
		return;
	shownPercent = percent;
	char text[96];
	_snprintf(text, sizeof(text), "Downloading XenonNow v%s: %d%%", newer.c_str(), percent);
	text[sizeof(text) - 1] = 0;
	UiSetStatus(text);
}

std::string Sha256Hex(const std::string& data) {
	unsigned char hash[32];
	mbedtls_sha256_ret((const unsigned char*)data.data(), data.size(), hash, 0);
	static const char hex[] = "0123456789abcdef";
	std::string out;
	for (int i = 0; i < 32; i++) {
		out += hex[hash[i] >> 4];
		out += hex[hash[i] & 15];
	}
	return out;
}

}  // namespace

void UpdateCheckStart() {
	if (InterlockedExchange(&started, 1))
		return;
	SetState(UPDATE_CHECKING);
	// A TLS handshake needs the bigger stack
	HANDLE thread = CreateThread(nullptr, 256 * 1024, Check, nullptr, CREATE_SUSPENDED, nullptr);
	if (!thread) {
		SetState(UPDATE_FAILED);
		return;
	}
	XSetThreadProcessor(thread, 2);
	ResumeThread(thread);
	CloseHandle(thread);
}

UpdateState UpdateGetState() {
	EnterCriticalSection(&lock);
	UpdateState s = state;
	LeaveCriticalSection(&lock);
	return s;
}

std::string UpdateAvailable() {
	EnterCriticalSection(&lock);
	std::string version = state == UPDATE_AVAILABLE ? newer : std::string();
	LeaveCriticalSection(&lock);
	return version;
}

bool UpdateInstallable() {
	EnterCriticalSection(&lock);
	bool ok = state == UPDATE_AVAILABLE && !assetUrl.empty();
	LeaveCriticalSection(&lock);
	return ok;
}

bool UpdateInstall(std::string& error) {
	if (!UpdateInstallable()) {
		error = "this release has no XEX to install";
		return false;
	}
	// The app replaces the file the console started; under another name the new version wouldn't be the one launched
	if (GetFileAttributesA(CURRENT) == (DWORD)-1) {
		error = "XenonNow isn't running as default.xex. Copy the update by hand instead";
		return false;
	}
	if (assetSize == 0 || assetSize > MAX_XEX || assetDigest.compare(0, 7, "sha256:") != 0) {
		error = "GitHub gave no size or checksum for the download";
		return false;
	}
	Log("Update: downloading v%s, %u bytes", newer.c_str(), assetSize);
	shownPercent = -1;
	Progress(0);
	// GitHub sends the file from its download servers: follow its redirects, https only
	std::string url = assetUrl;
	HttpResponse response;
	for (int hop = 0; hop < 4; hop++) {
		if (url.compare(0, 8, "https://") != 0) {
			error = "the download moved to an address that isn't https";
			return false;
		}
		if (!HttpRequest("GET", url, GitHubHeaders("application/octet-stream"), "", nullptr, response, error, Progress))
			return false;
		if (response.status < 300 || response.status > 399 || response.location.empty())
			break;
		url = response.location;
	}
	if (response.status != 200) {
		char text[64];
		_snprintf(text, sizeof(text), "the download failed (HTTP %d)", response.status);
		text[sizeof(text) - 1] = 0;
		error = text;
		return false;
	}
	// Exactly the file GitHub lists, and an XEX
	if (response.body.size() != assetSize) {
		error = "the download was incomplete";
		return false;
	}
	if (Sha256Hex(response.body) != assetDigest.substr(7)) {
		error = "the download's checksum doesn't match";
		return false;
	}
	if (response.body.compare(0, 4, "XEX2") != 0) {
		error = "the download isn't an Xbox 360 executable";
		return false;
	}
	UiSetStatus("Installing the update");
	if (!WriteFileString(NEW_FILE, response.body)) {
		DeleteFileA(NEW_FILE);
		error = "saving it failed. Is the drive full?";
		return false;
	}
	// This version stays as default.xex.old, to rename back if the new one misbehaves
	DeleteFileA(OLD_FILE);
	if (!MoveFileA(CURRENT, OLD_FILE)) {
		DeleteFileA(NEW_FILE);
		error = "default.xex couldn't be replaced";
		return false;
	}
	if (!MoveFileA(NEW_FILE, CURRENT)) {
		MoveFileA(OLD_FILE, CURRENT);
		DeleteFileA(NEW_FILE);
		error = "the new default.xex couldn't be put in place";
		return false;
	}
	Log("Update: v%s installed, the previous version is default.xex.old", newer.c_str());
	return true;
}
