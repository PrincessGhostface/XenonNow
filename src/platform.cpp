#include "platform.h"
#include <stdio.h>
#include <stdarg.h>
#include "settings.h"
#include "update.h"

volatile bool g_quitRequested = false;
volatile bool g_streaming = false;
volatile bool g_relaunch = false;
volatile bool g_leaveRunning = false;

static CRITICAL_SECTION logLock;
static char logLines[LOG_LINES][LOG_LINE_LENGTH];
static int logCount;
static HANDLE logFile = INVALID_HANDLE_VALUE;
static SOCKET logSocket = INVALID_SOCKET;
static IN_ADDR localAddress;

// The log file and broadcast are written by a thread of its own: each of them takes long enough to stall the stream
// (a single broadcast took 10-60 ms while streaming)
static std::string pendingFile;
static std::string pendingSend;    // lines for the broadcast, each ending in a newline
static CRITICAL_SECTION fileLock;
static HANDLE fileWake;

static void SendPending() {
	std::string lines;
	EnterCriticalSection(&logLock);
	lines.swap(pendingSend);
	LeaveCriticalSection(&logLock);
	size_t start = 0;
	while (start < lines.size()) {
		size_t end = lines.find('\n', start);
		if (end == std::string::npos)
			end = lines.size();
		std::string line = lines.substr(start, end - start);
		// No OutputDebugString: with the debug monitor (xbdm) loaded it traps into it and freezes the whole console, not
		// only this thread. The 5 second stats lines in a row stalled decoding by 100-150 ms every time.
		if (logSocket != INVALID_SOCKET) {
			sockaddr_in to;
			memset(&to, 0, sizeof(to));
			to.sin_family = AF_INET;
			to.sin_port = htons(47555);
			to.sin_addr.s_addr = INADDR_BROADCAST;
			sendto(logSocket, line.data(), (int)line.size(), 0, (sockaddr*)&to, sizeof(to));
		}
		start = end + 1;
	}
}

static void WritePending() {
	EnterCriticalSection(&fileLock);
	SendPending();
	std::string text;
	EnterCriticalSection(&logLock);
	text.swap(pendingFile);
	LeaveCriticalSection(&logLock);
	if (!text.empty() && logFile != INVALID_HANDLE_VALUE) {
		DWORD written;
		WriteFile(logFile, text.data(), (DWORD)text.size(), &written, NULL);
		FlushFileBuffers(logFile);
	}
	LeaveCriticalSection(&fileLock);
}

static DWORD WINAPI LogWriter(LPVOID) {
	DWORD lastWrite = Ms();
	while (true) {
		WaitForSingleObject(fileWake, 1000);
		if (Ms() - lastWrite >= 1000) {
			WritePending();
			lastWrite = Ms();
		} else {
			EnterCriticalSection(&fileLock);
			SendPending();
			LeaveCriticalSection(&fileLock);
		}
	}
}

void LogInit() {
	InitializeCriticalSection(&logLock);
	InitializeCriticalSection(&fileLock);
	// The app restarts after every game, so the last run's log is kept: it has why a game ended or was refused
	DeleteFileA("game:\\XenonNow.previous.log");
	MoveFileA("game:\\XenonNow.log", "game:\\XenonNow.previous.log");
	logFile = CreateFileA("game:\\XenonNow.log", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	fileWake = CreateEvent(NULL, FALSE, FALSE, NULL);
	HANDLE writer = CreateThread(nullptr, 64 * 1024, LogWriter, nullptr, CREATE_SUSPENDED, nullptr);
	XSetThreadProcessor(writer, 1);
	ResumeThread(writer);
	// First line of every log, so a log someone shares says which version wrote it
	Log("XenonNow v%s, built %s%s", XENONNOW_VERSION, __DATE__, GFN_DEVELOPER_OPTIONS ? ", developer build" : "");
}

void Log(const char* format, ...) {
	char text[512];
	va_list args;
	va_start(args, format);
	int length = _vsnprintf(text, sizeof(text) - 3, format, args);
	va_end(args);
	if (length < 0)
		length = sizeof(text) - 3;
	text[length] = 0;

	char line[560];
	DWORD now = Ms();
	int lineLength = _snprintf(line, sizeof(line) - 3, "[%5u.%03u] %s", now / 1000, now % 1000, text);
	if (lineLength < 0)
		lineLength = sizeof(line) - 3;
	line[lineLength] = 0;

	EnterCriticalSection(&logLock);
	strncpy(logLines[logCount % LOG_LINES], line, LOG_LINE_LENGTH - 1);
	logLines[logCount % LOG_LINES][LOG_LINE_LENGTH - 1] = 0;
	logCount++;
	if (logFile != INVALID_HANDLE_VALUE) {
		pendingFile.append(line, lineLength);
		pendingFile += "\r\n";
	}
	pendingSend.append(line, lineLength);
	pendingSend += '\n';
	LeaveCriticalSection(&logLock);
	if (fileWake)
		SetEvent(fileWake);
}

void LogFlush() {
	WritePending();
}

int LogCopyLines(char lines[][LOG_LINE_LENGTH], int max) {
	EnterCriticalSection(&logLock);
	int count = logCount < max ? logCount : max;
	if (count > LOG_LINES)
		count = LOG_LINES;
	for (int i = 0; i < count; i++)
		memcpy(lines[i], logLines[(logCount - count + i) % LOG_LINES], LOG_LINE_LENGTH);
	LeaveCriticalSection(&logLock);
	return count;
}

bool NetInit() {
	XNetStartupParams params;
	memset(&params, 0, sizeof(params));
	params.cfgSizeOfStruct = sizeof(params);
	params.cfgFlags = XNET_STARTUP_BYPASS_SECURITY;
	// Video arrives in bursts of a whole frame
	params.cfgSockDefaultRecvBufsizeInK = 255;
	if (XNetStartup(&params) != 0) {
		Log("XNetStartup failed");
		return false;
	}
	WSADATA wsa;
	if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
		Log("WSAStartup failed");
		return false;
	}

	XNADDR address;
	DWORD status = XNET_GET_XNADDR_PENDING;
	for (int i = 0; i < 150; i++) {
		status = XNetGetTitleXnAddr(&address);
		if (status != XNET_GET_XNADDR_PENDING)
			break;
		Sleep(100);
	}
	if (!(status & (XNET_GET_XNADDR_DHCP | XNET_GET_XNADDR_STATIC))) {
		Log("No network address (status %x), is the cable plugged in?", status);
		return false;
	}

	localAddress = address.ina;
	logSocket = OpenSocket(SOCK_DGRAM, IPPROTO_UDP);
	if (logSocket != INVALID_SOCKET) {
		BOOL on = TRUE;
		setsockopt(logSocket, SOL_SOCKET, SO_BROADCAST, (const char*)&on, sizeof(on));
	}
	Log("Network up, address %u.%u.%u.%u (status %x, %s)", address.ina.S_un.S_un_b.s_b1, address.ina.S_un.S_un_b.s_b2,
		address.ina.S_un.S_un_b.s_b3, address.ina.S_un.S_un_b.s_b4, status,
		(status & XNET_GET_XNADDR_DNS) ? "DNS servers set" : "no DNS servers");
	return true;
}

// Undocumented socket option other 360 homebrew uses for the same thing. Don't add 0x5802 (private) with it,
// that limits the socket to the local network
#define SO_MARKINSECURE 0x5801

SOCKET OpenSocket(int type, int protocol) {
	SOCKET s = socket(AF_INET, type, protocol);
	if (s != INVALID_SOCKET) {
		BOOL on = TRUE;
		setsockopt(s, SOL_SOCKET, SO_MARKINSECURE, (const char*)&on, sizeof(on));
	}
	return s;
}

IN_ADDR NetLocalAddress() {
	return localAddress;
}

void RandomBytes(void* buffer, size_t length) {
	XNetRandom((BYTE*)buffer, (UINT)length);
}

DWORD Ms() {
	return GetTickCount();
}

uint64_t UnixTime() {
	FILETIME ft;
	GetSystemTimeAsFileTime(&ft);
	uint64_t ticks = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
	return ticks / 10000000ULL - 11644473600ULL;
}

bool ReadFileString(const char* path, std::string& text) {
	HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return false;
	DWORD size = GetFileSize(file, NULL);
	text.resize(size);
	DWORD read = 0;
	BOOL ok = size == 0 || ReadFile(file, &text[0], size, &read, NULL);
	CloseHandle(file);
	return ok && read == size;
}

bool WriteFileString(const char* path, const std::string& text) {
	HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return false;
	DWORD written = 0;
	BOOL ok = text.empty() || WriteFile(file, text.data(), (DWORD)text.size(), &written, NULL);
	FlushFileBuffers(file);
	CloseHandle(file);
	return ok && written == text.size();
}
