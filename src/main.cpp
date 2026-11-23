#include "platform.h"
#include "ui.h"
#include "gfn.h"

static volatile bool workerDone = false;

static DWORD WINAPI Worker(LPVOID) {
	GfnRun();
	workerDone = true;
	return 0;
}

void __cdecl main() {
	LogInit();
	if (!UiInit()) {
		Log("Direct3D setup failed");
		return;
	}
	HANDLE worker = CreateThread(nullptr, 256 * 1024, Worker, nullptr, 0, nullptr);
	// The worker's network calls block, keep it off the thread that draws
	XSetThreadProcessor(worker, 2);

	while (true) {
		UiFrame();
		bool back = false;
		for (DWORD i = 0; i < XUSER_MAX_COUNT; i++) {
			XINPUT_STATE state;
			if (XInputGetState(i, &state) != ERROR_SUCCESS)
				continue;
			WORD buttons = state.Gamepad.wButtons;
			// During a stream Back is the game's, quitting takes Back and Start together
			if ((buttons & XINPUT_GAMEPAD_BACK) && (!g_streaming || (buttons & XINPUT_GAMEPAD_START)))
				back = true;
		}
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
	XLaunchNewImage(XLAUNCH_KEYWORD_DEFAULT_APP, 0);
}
