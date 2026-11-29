#pragma once
#include <string>
#include <vector>

// A QR code for text up to 2953 bytes: byte mode, error correction level L (a screen doesn't get scratched, and
// lighter correction keeps the modules bigger), versions 1-40. size is the modules per side (21-177);
// dark[y * size + x] is true for dark modules. Returns false when the text doesn't fit.
bool QrEncode(const std::string& text, std::vector<bool>& dark, int& size);
