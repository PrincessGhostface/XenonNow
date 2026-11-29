#pragma once
#include "platform.h"
#include "catalog.h"
#include <string>
#include <vector>

// A text screen on Direct3D: a title, a status line, the sign-in code when there is one, and the log; or the game list
// and settings menus
bool UiInit();
void UiFrame();
// Developer option: saves the next frame to game:\screenshots\XenonNow-NNNN.png (does nothing in a release build)
void UiScreenshot();

// Thread safe, called from the worker
void UiSetStatus(const char* status);
void UiShowCode(const char* url, const char* code);
void UiHideCode();
// The logins the sign-in screen offers (NVIDIA and the GeForce NOW partners), picked with left/right while the code
// shows. An empty list hides the picker. UiProviderChoice is the one picked now.
void UiSetProviders(const std::vector<std::string>& names, int selected, int recommended);
int UiProviderChoice();
// The game being started, for the in-game menu
void UiSetPlaying(const char* title);

// The game list. The worker calls UiChooseGame and waits while the render thread runs the menu from controller input
// (UiInput). The lists stay the worker's and unchanged while it waits.
enum MenuAction {
	MENU_PLAY,        // appId and title are set
	MENU_LOAD_ALL,    // the All games tab was opened before that list was fetched
	MENU_SIGN_OUT,
	MENU_UPDATE,      // the player confirmed installing the newer release (update.h)
	MENU_BENCHMARK,   // run the decoder benchmark on game:\record.avc (developer option)
	MENU_QUIT
};
struct MenuResult {
	MenuAction action;
	std::string appId, title;
	bool resume;      // MENU_PLAY: pick up the session left running (UiSetRunning) instead of starting one
};
// The game left running in the cloud (its appId, empty if none), before UiChooseGame: it goes first on Home and its page
// offers RESUME
void UiSetRunning(const std::string& appId);
MenuResult UiChooseGame(const std::vector<Game>* library, const std::vector<Game>* all, bool allLoaded);
// Render thread: whether the menu has the controller, and the first connected controller's state each frame
bool UiMenuActive();
void UiInput(const XINPUT_GAMEPAD& pad);
