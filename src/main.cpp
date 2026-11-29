#include "platform.h"
#include "ui.h"
#include "gfn.h"
#include "video.h"
#include "http.h"
#include "settings.h"
#include <string.h>

static volatile bool workerDone = false;

static DWORD WINAPI Worker(LPVOID) {
	std::string flag;
	if (ReadFileString("game:\\bench.txt", flag)) {
		UiSetStatus("Benchmarking the decoder");
		NetInit();    // the log reaches tools/loglisten.py over the network
		UiSetStatus(VideoBenchmark().c_str());
		workerDone = true;
		return 0;
	}
	GfnRun();
	workerDone = true;
	return 0;
}

void __cdecl main() {
	LogInit();
	HttpInit();
	if (!UiInit()) {
		Log("Direct3D setup failed");
		LogFlush();    // the network is not up yet: game:\XenonNow.log has the reason
		return;
	}
	HANDLE worker = CreateThread(nullptr, 256 * 1024, Worker, nullptr, 0, nullptr);
	// The worker's network calls block, keep it off the thread that draws
	XSetThreadProcessor(worker, 2);

	DWORD comboSince = 0;
	bool sticksHeld = false;
	while (true) {
		UiFrame();
		bool back = false, a = false, havePad = false, comboHeld = false, sticks = false;
		XINPUT_GAMEPAD pad;
		memset(&pad, 0, sizeof(pad));
		for (DWORD i = 0; i < XUSER_MAX_COUNT; i++) {
			XINPUT_STATE state;
			if (XInputGetState(i, &state) != ERROR_SUCCESS)
				continue;
			if (!havePad) {
				pad = state.Gamepad;
				havePad = true;
			}
			WORD buttons = state.Gamepad.wButtons;
			// During a stream Back is the game's and Back + Start opens the overlay menu (overlay.cpp), which exits the
			// game. Holding Back + Start for 3 s quits even when the overlay can't run.
			bool combo = (buttons & XINPUT_GAMEPAD_BACK) && (buttons & XINPUT_GAMEPAD_START);
			if (combo)
				comboHeld = true;
			if ((buttons & XINPUT_GAMEPAD_BACK) && !g_streaming)
				back = true;
			if (buttons & XINPUT_GAMEPAD_A)
				a = true;
#if GFN_DEVELOPER_OPTIONS
			// Developer option: both sticks clicked together take a screenshot
			if ((buttons & XINPUT_GAMEPAD_LEFT_THUMB) && (buttons & XINPUT_GAMEPAD_RIGHT_THUMB))
				sticks = true;
#endif
		}
#if GFN_DEVELOPER_OPTIONS
		if (sticks && !sticksHeld) {
			UiScreenshot();
			if (g_streaming)
				VideoStartRecording();
		}
		sticksHeld = sticks;
#endif
		if (!comboHeld || !g_streaming)
			comboSince = 0;
		else if (!comboSince)
			comboSince = Ms();
		else if (Ms() - comboSince >= 3000)
			back = true;
		// The game list and settings take the controller while they're shown
		UiInput(pad);
		if (UiMenuActive())
			continue;
		// After a game: straight back to the list when the player quit it, otherwise once the message was read
		if (workerDone && g_relaunch && (g_quitRequested || back || a))
			break;
		if (back && !g_quitRequested) {
			g_quitRequested = true;
			if (!workerDone) {
				Log("Quitting after the session is ended");
				UiSetStatus("Quitting, ending the session first");
			}
		}
		if (g_quitRequested && workerDone)
			break;
	}
	LogFlush();
	if (g_relaunch)
		XLaunchNewImage("game:\\default.xex", 0);
	XLaunchNewImage(XLAUNCH_KEYWORD_DEFAULT_APP, 0);
}
