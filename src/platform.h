#pragma once
#include <xtl.h>
#include <winsockx.h>
#include <stdint.h>
#include <string>

// Log lines go to the screen, to game:\XenonNow.log and as UDP broadcasts to port 47555 (tools\loglisten.py)
void LogInit();
void Log(const char* format, ...);
// A thread writes the file about once a second, this writes out the rest now
void LogFlush();

#define LOG_LINE_LENGTH 110
#define LOG_LINES 40
// Copies the newest lines, oldest first, returns how many
int LogCopyLines(char lines[][LOG_LINE_LENGTH], int max);

// Starts XNet with Xbox Live security bypassed and Winsock, waits up to 15 s for an address
bool NetInit();
// A socket marked insecure, retail kernels drop plain TCP/UDP from any other
SOCKET OpenSocket(int type, int protocol);
// The console's address on the local network, valid after NetInit
IN_ADDR NetLocalAddress();

void RandomBytes(void* buffer, size_t length);
DWORD Ms();
// Seconds since 1970 from the console clock, which the user set in the dashboard
uint64_t UnixTime();

bool ReadFileString(const char* path, std::string& text);
bool WriteFileString(const char* path, const std::string& text);

// Set by the main thread when the user asks to quit, the worker finishes what it's doing first
extern volatile bool g_quitRequested;
// Set by the worker while a stream runs: Back belongs to the game then, Back+Start quits
extern volatile bool g_streaming;
// Set by the worker when it's done with a game: the app restarts itself into the game list instead of quitting
extern volatile bool g_relaunch;
// Set with g_quitRequested when the player leaves the game running in the cloud: the worker doesn't end the session
extern volatile bool g_leaveRunning;
