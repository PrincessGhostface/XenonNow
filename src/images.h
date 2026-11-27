#pragma once
#include <xtl.h>
#include <string>

// Game pictures from NVIDIA's image server: a thread of its own downloads the ones the screens ask for while a menu is
// up, and the render thread turns them into textures. Pictures that haven't been drawn for a while are freed.

// Render thread, after the device exists
void ImagesInit(D3DDevice* device);
// Render thread, once a frame: makes at most one texture from a finished download, frees unused ones
void ImagesFrame();
// Render thread: the picture's texture, or nullptr while it loads (asking for it). Pictures with a higher urgency are
// fetched first (0: in the order they were last asked for).
D3DTexture* ImagesGet(const std::string& url, int urgency = 0);
// Worker thread, before it uses the network itself: waits for a download in progress to finish
void ImagesWaitIdle();
