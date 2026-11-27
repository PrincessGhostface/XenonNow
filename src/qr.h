#pragma once
#include <string>
#include <vector>

// A QR code for text up to 106 bytes: byte mode, error correction level M, versions 1-6. size is the modules per side
// (21-41); dark[y * size + x] is true for dark modules. Returns false when the text doesn't fit.
bool QrEncode(const std::string& text, std::vector<bool>& dark, int& size);
