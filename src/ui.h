#pragma once

// A text screen on Direct3D: a title, a status line, the sign-in code when there is one, and the log
bool UiInit();
void UiFrame();

// Thread safe, called from the worker
void UiSetStatus(const char* status);
void UiShowCode(const char* url, const char* code);
void UiHideCode();
