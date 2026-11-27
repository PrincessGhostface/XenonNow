#pragma once
#include <xtl.h>
#include <string>

// A small 2D renderer on the GPU for the UI: rounded rectangles with borders, gradients and soft edges, round-capped
// lines, and anti-aliased text in the baked fonts (ui_fonts.h). Coordinates are pixels of the 1920x1080 design,
// scaled to whatever the back buffer is. Render thread only.
namespace Draw {

// Text styles, in the order tools/build_fonts.py bakes them
enum Font {
	BODY, SMALL, LABEL, LABEL_BOLD, CAPS, BUTTON, KEY, TILE, CHIP, H2, TITLE, H1, HERO, CODE,
	LOGO_BOLD, LOGO_LIGHT, LOGO_BOLD_LARGE, LOGO_LIGHT_LARGE
};

bool Init(D3DDevice* device);
// Starts a frame's UI drawing on a back buffer of this size; End sends what's left to the GPU
void Begin(int backBufferWidth, int backBufferHeight);
void End();
// Everything drawn after this is this opaque (0-1), for fading screens in and out
void SetOpacity(float opacity);

// Colors are 0xAARRGGBB
struct Box {
	float x, y, w, h;
	DWORD fill[4];          // top left, top right, bottom left, bottom right: gradients by corner
	float radius;
	float border;           // a border this wide inside the edge, in borderColor
	DWORD borderColor;
	float soft;             // edge blur in pixels, for glows and shadows (0: crisp)
	Box(float x, float y, float w, float h, DWORD color, float radius = 0);
	Box& Vertical(DWORD top, DWORD bottom);
	Box& Horizontal(DWORD left, DWORD right);
	Box& Diagonal(DWORD topLeft, DWORD bottomRight);
	Box& Outline(float width, DWORD color);
	Box& Soft(float pixels);
};
void Shape(const Box& box);
void Rect(float x, float y, float w, float h, DWORD color, float radius = 0);
void Circle(float centerX, float centerY, float radius, DWORD color);
void Ring(float centerX, float centerY, float radius, float width, DWORD color);
// A round-capped line, its color going from start to end
void Line(float x0, float y0, float x1, float y1, float width, DWORD start, DWORD end);

// A picture in the box, rounded like a Box, showing the part of it from u0, v0 to u1, v1, multiplied by tint
void Image(D3DTexture* texture, float x, float y, float w, float h, float radius, float u0 = 0, float v0 = 0,
	float u1 = 1, float v1 = 1, DWORD tint = 0xFFFFFFFF);
// The picture's u, v range that covers a box of this shape without stretching (cropping the middle)
void Cover(D3DTexture* texture, float w, float h, float& u0, float& v0, float& u1, float& v1);

// Text whose line box (1.2 x the font size, as in the design) has its top left at x, y; returns the x after it.
// spacing adds pixels after each letter. UTF-8, with the symbols build_fonts.py bakes.
float Text(float x, float y, Font font, const char* text, DWORD color, float spacing = 0);
float TextWidth(Font font, const char* text, float spacing = 0);
// The text, cut with an ellipsis to fit width
std::string Fit(Font font, const std::string& text, float width, float spacing = 0);
// Centered or right-aligned in the box from x to x + width
void TextCentered(float x, float y, float width, Font font, const char* text, DWORD color, float spacing = 0);
void TextRight(float right, float y, Font font, const char* text, DWORD color, float spacing = 0);
// Centered in the box from x to x + width with its capital letters centered on y, for labels inside shapes
void TextMiddle(float x, float y, float width, Font font, const char* text, DWORD color, float spacing = 0);
// Wrapped to width, returns the y below the last line
float TextWrapped(float x, float y, float width, Font font, const char* text, DWORD color, float lineHeight = 0);
int FontSize(Font font);

}  // namespace Draw
