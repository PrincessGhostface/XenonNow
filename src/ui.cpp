#include "ui.h"
#include "platform.h"
#include "video.h"
#include "settings.h"
#include "overlay.h"
#include <xgraphics.h>
#include <d3dx9.h>
#include <stdio.h>
#include <string.h>

namespace {

// 5x7 pixel font for ASCII 32-127, one byte per row, bit 4 is the left column. Drawn for gfn360.
const unsigned char font[96][7] = {
	{ 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 },  // space !
	{ 0x0A, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00 }, { 0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A },  // " #
	{ 0x04, 0x0F, 0x14, 0x0E, 0x05, 0x1E, 0x04 }, { 0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03 },  // $ %
	{ 0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D }, { 0x04, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00 },  // & '
	{ 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 }, { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 },  // ( )
	{ 0x00, 0x04, 0x15, 0x0E, 0x15, 0x04, 0x00 }, { 0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00 },  // * +
	{ 0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08 }, { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 },  // , -
	{ 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C }, { 0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x00 },  // . /
	{ 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E }, { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },  // 0 1
	{ 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F }, { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E },  // 2 3
	{ 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 }, { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E },  // 4 5
	{ 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E }, { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 },  // 6 7
	{ 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E }, { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C },  // 8 9
	{ 0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00 }, { 0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x04, 0x08 },  // : ;
	{ 0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02 }, { 0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00 },  // < =
	{ 0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08 }, { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04 },  // > ?
	{ 0x0E, 0x11, 0x01, 0x0D, 0x15, 0x15, 0x0E }, { 0x0E, 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11 },  // @ A
	{ 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E }, { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E },  // B C
	{ 0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C }, { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F },  // D E
	{ 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 }, { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F },  // F G
	{ 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 }, { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E },  // H I
	{ 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C }, { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 },  // J K
	{ 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F }, { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 },  // L M
	{ 0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11 }, { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },  // N O
	{ 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 }, { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D },  // P Q
	{ 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 }, { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E },  // R S
	{ 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 }, { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },  // T U
	{ 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 }, { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A },  // V W
	{ 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 }, { 0x11, 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04 },  // X Y
	{ 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F }, { 0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E },  // Z [
	{ 0x00, 0x10, 0x08, 0x04, 0x02, 0x01, 0x00 }, { 0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E },  // backslash ]
	{ 0x04, 0x0A, 0x11, 0x00, 0x00, 0x00, 0x00 }, { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F },  // ^ _
	{ 0x08, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00 }, { 0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F },  // ` a
	{ 0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x1E }, { 0x00, 0x00, 0x0E, 0x10, 0x10, 0x11, 0x0E },  // b c
	{ 0x01, 0x01, 0x0D, 0x13, 0x11, 0x11, 0x0F }, { 0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E },  // d e
	{ 0x06, 0x09, 0x08, 0x1C, 0x08, 0x08, 0x08 }, { 0x00, 0x0F, 0x11, 0x11, 0x0F, 0x01, 0x0E },  // f g
	{ 0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x11 }, { 0x04, 0x00, 0x0C, 0x04, 0x04, 0x04, 0x0E },  // h i
	{ 0x02, 0x00, 0x06, 0x02, 0x02, 0x12, 0x0C }, { 0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12 },  // j k
	{ 0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E }, { 0x00, 0x00, 0x1A, 0x15, 0x15, 0x11, 0x11 },  // l m
	{ 0x00, 0x00, 0x16, 0x19, 0x11, 0x11, 0x11 }, { 0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E },  // n o
	{ 0x00, 0x00, 0x1E, 0x11, 0x1E, 0x10, 0x10 }, { 0x00, 0x00, 0x0D, 0x13, 0x0F, 0x01, 0x01 },  // p q
	{ 0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10 }, { 0x00, 0x00, 0x0E, 0x10, 0x0E, 0x01, 0x1E },  // r s
	{ 0x08, 0x08, 0x1C, 0x08, 0x08, 0x09, 0x06 }, { 0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0D },  // t u
	{ 0x00, 0x00, 0x11, 0x11, 0x11, 0x0A, 0x04 }, { 0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0A },  // v w
	{ 0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11 }, { 0x00, 0x00, 0x11, 0x11, 0x0F, 0x01, 0x0E },  // x y
	{ 0x00, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F }, { 0x02, 0x04, 0x04, 0x08, 0x04, 0x04, 0x02 },  // z {
	{ 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 }, { 0x08, 0x04, 0x04, 0x02, 0x04, 0x04, 0x08 },  // | }
	{ 0x00, 0x00, 0x08, 0x15, 0x02, 0x00, 0x00 }, { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },  // ~ DEL
};

const int CANVAS_W = 640, CANVAS_H = 360;
const DWORD BACKGROUND = 0xFF101418, TEXT = 0xFFD8DEE4, DIM = 0xFF7A8794, ACCENT = 0xFF76B900, CODE_BG = 0xFF1E252C;
const DWORD SELECTED_TEXT = 0xFF101418;

struct Vertex { float x, y, u, v; };

D3DDevice* device;
D3DVertexDeclaration* declaration;
D3DVertexShader* vertexShader;
D3DPixelShader* pixelShader;
D3DPixelShader* overlayShader;    // the canvas with its alpha, over the video
D3DTexture* textures[2];
int nextTexture;
D3DPixelShader* yuvShader;
D3DTexture* videoTextures[2][3];    // two sets of Y, U, V planes, drawn alternately
int videoWidth, videoHeight, videoSet = -1;
unsigned int videoNumber;
DWORD canvas[CANVAS_W * CANVAS_H];

CRITICAL_SECTION stateLock;
char status[160] = "Starting";
char codeUrl[200];
char code[32];

// Menus: the worker waits in UiChooseGame while the render thread runs them. The lists are only read while
// menuActive is set, and the worker leaves them alone until menuDone.
volatile bool menuActive;
HANDLE menuDone;
MenuResult menuResult;
const std::vector<Game>* lists[2];
bool allLoaded;
int tab;                    // 0 library, 1 all games
int selected[2], top[2];
bool settingsOpen;
int settingsRow;
Settings settings;
const int SETTINGS_ROWS = 4;
const int LIST_TOP = 62, ROW_HEIGHT = 20, LIST_ROWS = 13, TITLE_CHARS = 44;

// Held buttons repeat after REPEAT_DELAY_MS, every REPEAT_MS
const DWORD REPEAT_DELAY_MS = 400, REPEAT_MS = 70;
WORD lastButtons;
DWORD pressedAt, repeatedAt;

const char vsSource[] =
	"struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };\n"
	"V main(V v) { return v; }\n";
const char psSource[] =
	"sampler canvas : register(s0);\n"
	"float4 main(float2 uv : TEXCOORD0) : COLOR { return float4(tex2D(canvas, uv).rgb, 1); }\n";

const char overlaySource[] =
	"sampler canvas : register(s0);\n"
	"float4 main(float2 uv : TEXCOORD0) : COLOR { return tex2D(canvas, uv); }\n";

// YUV to RGB with the stream's levels and matrix: c0 = (Y offset, Y scale), c1-c3 = the U and V weights of R, G, B
const char yuvSource[] =
	"sampler y : register(s0);\n"
	"sampler u : register(s1);\n"
	"sampler v : register(s2);\n"
	"float4 levels : register(c0);\n"
	"float4 red : register(c1);\n"
	"float4 green : register(c2);\n"
	"float4 blue : register(c3);\n"
	"float4 main(float2 uv : TEXCOORD0) : COLOR {\n"
	"  float Y = (tex2D(y, uv).r - levels.x) * levels.y;\n"
	"  float2 C = float2(tex2D(u, uv).r - 0.5, tex2D(v, uv).r - 0.5);\n"
	"  return float4(saturate(Y + dot(red.xy, C)), saturate(Y + dot(green.xy, C)), saturate(Y + dot(blue.xy, C)), 1);\n"
	"}\n";

// Shader constants for SetYuvConstants
bool videoFullRange, videoBt601;

void SetYuvConstants() {
	// Video levels put black at 16 and white at 235 (240 for colour)
	float yOffset = videoFullRange ? 0.0f : 16.0f / 255, yScale = videoFullRange ? 1.0f : 255.0f / 219;
	float c = videoFullRange ? 1.0f : 255.0f / 224;
	// R = Y + rv V, G = Y + gu U + gv V, B = Y + bu U
	float rv = videoBt601 ? 1.402f : 1.5748f, gu = videoBt601 ? -0.344136f : -0.187324f;
	float gv = videoBt601 ? -0.714136f : -0.468124f, bu = videoBt601 ? 1.772f : 1.8556f;
	float constants[16] = {
		yOffset, yScale, 0, 0,
		0, rv * c, 0, 0,
		gu * c, gv * c, 0, 0,
		bu * c, 0, 0, 0,
	};
	device->SetPixelShaderConstantF(0, constants, 4);
}

ID3DXBuffer* Compile(const char* source, const char* profile) {
	ID3DXBuffer* code = nullptr;
	ID3DXBuffer* errors = nullptr;
	HRESULT hr = D3DXCompileShader(source, (UINT)strlen(source), nullptr, nullptr, "main", profile, 0, &code, &errors, nullptr);
	if (errors) {
		Log("Shader: %s", (const char*)errors->GetBufferPointer());
		errors->Release();
	}
	return SUCCEEDED(hr) ? code : nullptr;
}

void Fill(int x, int y, int w, int h, DWORD color) {
	for (int j = y; j < y + h && j < CANVAS_H; j++)
		for (int i = x; i < x + w && i < CANVAS_W; i++)
			if (i >= 0 && j >= 0)
				canvas[j * CANVAS_W + i] = color;
}

// Draws text at scale pixels per font pixel, returns the x after it
int Text(int x, int y, const char* text, DWORD color, int scale) {
	for (; *text; text++) {
		unsigned char c = (unsigned char)*text;
		const unsigned char* glyph = font[(c >= 32 && c < 128) ? c - 32 : '?' - 32];
		for (int row = 0; row < 7; row++)
			for (int col = 0; col < 5; col++)
				if (glyph[row] & (0x10 >> col))
					Fill(x + col * scale, y + row * scale, scale, scale, color);
		x += 6 * scale;
	}
	return x;
}

// Text cut to fit "chars" characters, with ".." when it was longer
std::string Fit(const std::string& text, size_t chars) {
	if (text.size() <= chars)
		return text;
	return text.substr(0, chars - 2) + "..";
}

void DrawSettings() {
	Text(20, 40, "Settings", TEXT, 2);
	char values[SETTINGS_ROWS][64];
	const char* names[SETTINGS_ROWS] = { "Resolution", "Deblocking", "Max bitrate", "Sign out" };
	const char* notes[SETTINGS_ROWS] = {
		settings.hd ? "Sharper, but the console decodes it slower" : "Smoother: 43% fewer pixels to decode",
		settings.deblocking ? "Smooths block edges, costs decode time" : "Faster decoding, blocky picture",
		"Lower helps on Wi-Fi or a busy connection: blurrier, but smoother",
		"Forget this console's GeForce NOW login",
	};
	_snprintf(values[0], 64, "< %s >", settings.hd ? "1280x720" : "960x544");
	_snprintf(values[1], 64, "< %s >", settings.deblocking ? "On" : "Off");
	_snprintf(values[2], 64, "< %d Mbps >", settings.maxKbps / 1000);
	_snprintf(values[3], 64, "Press A");
	for (int i = 0; i < SETTINGS_ROWS; i++) {
		int y = 70 + i * 44;
		bool on = i == settingsRow;
		if (on)
			Fill(14, y - 4, CANVAS_W - 28, 40, CODE_BG);
		Text(24, y, names[i], on ? ACCENT : TEXT, 2);
		Text(300, y, values[i], on ? ACCENT : TEXT, 2);
		Text(24, y + 20, notes[i], DIM, 1);
	}
	Text(12, CANVAS_H - 14, "Up/Down: choose   Left/Right: change   B: back (saves)   Changes apply to the next game", DIM, 1);
}

void DrawGameList() {
	const std::vector<Game>* list = lists[tab];
	char label[64];
	_snprintf(label, sizeof(label), "Library (%u)", lists[0] ? (unsigned)lists[0]->size() : 0);
	label[sizeof(label) - 1] = 0;
	int x = Text(20, 38, label, tab == 0 ? ACCENT : DIM, 2);
	x = Text(x + 24, 38, "All games", tab == 1 ? ACCENT : DIM, 2);
	Fill(20, 56, CANVAS_W - 40, 1, CODE_BG);
	if (!list || list->empty()) {
		Text(24, LIST_TOP + 8, tab == 0 ? "No games in your library yet. Press RB for all games." : "No games found.", DIM, 1);
	} else {
		int& sel = selected[tab];
		int& first = top[tab];
		if (sel >= (int)list->size())
			sel = (int)list->size() - 1;
		if (sel < first)
			first = sel;
		if (sel >= first + LIST_ROWS)
			first = sel - LIST_ROWS + 1;
		for (int row = 0; row < LIST_ROWS && first + row < (int)list->size(); row++) {
			const Game& game = (*list)[first + row];
			int y = LIST_TOP + row * ROW_HEIGHT;
			bool on = first + row == sel;
			if (on)
				Fill(14, y - 3, CANVAS_W - 28, ROW_HEIGHT, ACCENT);
			Text(20, y, Fit(game.title, TITLE_CHARS).c_str(), on ? SELECTED_TEXT : TEXT, 2);
			Text(CANVAS_W - 20 - 6 * (int)game.store.size(), y + 4, game.store.c_str(), on ? SELECTED_TEXT : DIM, 1);
		}
		char position[32];
		_snprintf(position, sizeof(position), "%d / %u", sel + 1, (unsigned)list->size());
		position[sizeof(position) - 1] = 0;
		Text(CANVAS_W - 20 - 6 * (int)strlen(position), 42, position, DIM, 1);
	}
	Text(12, CANVAS_H - 14, "A: play   LB/RB: library / all games   LT/RT: page   Y: settings   Back: quit", DIM, 1);
}

void DrawCanvas() {
	Fill(0, 0, CANVAS_W, CANVAS_H, BACKGROUND);
	Text(12, 10, "gfn360", ACCENT, 2);
	Text(92, 14, "GeForce NOW for Xbox 360", DIM, 1);
	if (menuActive) {
		if (settingsOpen)
			DrawSettings();
		else
			DrawGameList();
		return;
	}

	EnterCriticalSection(&stateLock);
	char statusCopy[160], urlCopy[200], codeCopy[32];
	strcpy(statusCopy, status);
	strcpy(urlCopy, codeUrl);
	strcpy(codeCopy, code);
	LeaveCriticalSection(&stateLock);

	Text(12, 34, statusCopy, TEXT, 1);
	int logTop = 50;
	if (codeCopy[0]) {
		Fill(12, 48, CANVAS_W - 24, 78, CODE_BG);
		Text(20, 54, "Sign in on your phone or PC:", DIM, 1);
		Text(20, 66, urlCopy, TEXT, 1);
		Text(20, 80, "Code:", DIM, 1);
		Text(20, 92, codeCopy, ACCENT, 4);
		logTop = 134;
	}

	char lines[LOG_LINES][LOG_LINE_LENGTH];
	int maxLines = (CANVAS_H - 20 - logTop) / 9;
	int count = LogCopyLines(lines, maxLines < LOG_LINES ? maxLines : LOG_LINES);
	for (int i = 0; i < count; i++) {
		lines[i][104] = 0;   // the canvas fits 104 characters
		Text(12, logTop + i * 9, lines[i], DIM, 1);
	}
	Text(12, CANVAS_H - 14, "Back: quit", DIM, 1);
}

const DWORD PANEL = 0xE8101418, CLEAR = 0x00000000, KEY_BG = 0xE81E252C;

// Cursor mode's controls show for a few seconds after it's turned on
bool CursorHint(const OverlayView& view) {
	return view.cursor && !view.keyboard && !view.menu && Ms() - view.cursorOnAt < 5000;
}

void DrawOverlay(const OverlayView& view) {
	Fill(0, 0, CANVAS_W, CANVAS_H, CLEAR);
	if (view.keyboard) {
		const int cell = 50, rowHeight = 22, left = (CANVAS_W - KEYBOARD_COLUMNS * cell) / 2;
		int topY = CANVAS_H - 16 - KEYBOARD_ROWS * rowHeight - 14;
		Fill(left - 8, topY - 8, KEYBOARD_COLUMNS * cell + 16, KEYBOARD_ROWS * rowHeight + 30, PANEL);
		for (int row = 0; row < KEYBOARD_ROWS; row++)
			for (int column = 0; column < KEYBOARD_COLUMNS; column++) {
				const char* label = OverlayKeyLabel(row, column, view.shift);
				bool on = row == view.keyRow && column == view.keyColumn;
				int x = left + column * cell, y = topY + row * rowHeight;
				bool shiftKey = row == KEYBOARD_SPECIAL_ROW && column == 0 && view.shift;
				Fill(x + 1, y, cell - 2, rowHeight - 2, on ? ACCENT : shiftKey ? DIM : KEY_BG);
				int scale = strlen(label) > 1 ? 1 : 2;
				int textWidth = 6 * scale * (int)strlen(label);
				Text(x + (cell - textWidth) / 2, y + (rowHeight - 2 - 7 * scale) / 2, label, on ? SELECTED_TEXT : TEXT,
					scale);
			}
		Text(left, topY + KEYBOARD_ROWS * rowHeight + 6,
			"A: type  X: backspace  Y: space  LB: shift  RB: enter  B: close", DIM, 1);
	}
	if (CursorHint(view)) {
		{
			const char* hint = "Cursor  A: click  B: right click  X: middle  Y: keyboard  Back+Start: menu";
			Fill(0, CANVAS_H - 13, 12 + 6 * (int)strlen(hint), 13, 0xA0101418);
			Text(6, CANVAS_H - 10, hint, TEXT, 1);
		}
	}
	if (view.menu) {
		const int w = 280, h = 40 + MENU_ROWS * 24 + 18, x = (CANVAS_W - w) / 2, y = (CANVAS_H - h) / 2;
		Fill(x, y, w, h, PANEL);
		Text(x + 12, y + 10, "gfn360", ACCENT, 2);
		for (int row = 0; row < MENU_ROWS; row++) {
			int rowY = y + 36 + row * 24;
			bool on = row == view.menuRow;
			if (on)
				Fill(x + 6, rowY - 4, w - 12, 22, ACCENT);
			Text(x + 14, rowY, OverlayMenuLabel(row, view), on ? SELECTED_TEXT : TEXT, 2);
		}
		Text(x + 12, y + h - 14, "A: choose   B: back to game", DIM, 1);
	}
}

void FinishMenu(MenuAction action) {
	menuResult.action = action;
	if (action == MENU_PLAY) {
		const Game& game = (*lists[tab])[selected[tab]];
		menuResult.appId = game.appId;
		menuResult.title = game.title;
	}
	menuActive = false;
	SetEvent(menuDone);
}

void SettingsInput(WORD pressed) {
	if (pressed & XINPUT_GAMEPAD_DPAD_UP)
		settingsRow = (settingsRow + SETTINGS_ROWS - 1) % SETTINGS_ROWS;
	if (pressed & XINPUT_GAMEPAD_DPAD_DOWN)
		settingsRow = (settingsRow + 1) % SETTINGS_ROWS;
	int step = (pressed & XINPUT_GAMEPAD_DPAD_RIGHT) ? 1 : (pressed & XINPUT_GAMEPAD_DPAD_LEFT) ? -1 : 0;
	if ((pressed & XINPUT_GAMEPAD_A) && settingsRow < 2)
		step = 1;
	if (step && settingsRow == 0)
		settings.hd = !settings.hd;
	if (step && settingsRow == 1)
		settings.deblocking = !settings.deblocking;
	if (step && settingsRow == 2) {
		int at = 0;
		for (int i = 0; i < BITRATE_CHOICE_COUNT; i++)
			if (BITRATE_CHOICES[i] == settings.maxKbps)
				at = i;
		settings.maxKbps = BITRATE_CHOICES[(at + step + BITRATE_CHOICE_COUNT) % BITRATE_CHOICE_COUNT];
	}
	if ((pressed & XINPUT_GAMEPAD_A) && settingsRow == 3) {
		settingsOpen = false;
		FinishMenu(MENU_SIGN_OUT);
		return;
	}
	if (pressed & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_Y | XINPUT_GAMEPAD_BACK)) {
		if (!SettingsSave(settings))
			Log("Settings: saving failed");
		settingsOpen = false;
	}
}

void ListInput(WORD pressed) {
	if (pressed & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) {
		tab ^= 1;
		if (tab == 1 && !allLoaded) {
			FinishMenu(MENU_LOAD_ALL);
			return;
		}
	}
	const std::vector<Game>* list = lists[tab];
	int count = list ? (int)list->size() : 0;
	int& sel = selected[tab];
	int move = 0;
	if (pressed & XINPUT_GAMEPAD_DPAD_UP)
		move = -1;
	if (pressed & XINPUT_GAMEPAD_DPAD_DOWN)
		move = 1;
	if (pressed & XINPUT_GAMEPAD_DPAD_LEFT)
		move = -LIST_ROWS;
	if (pressed & XINPUT_GAMEPAD_DPAD_RIGHT)
		move = LIST_ROWS;
	if (count) {
		if (move == -1 && sel == 0)
			sel = count - 1;    // wrap around at the ends, but paging stops there
		else if (move == 1 && sel == count - 1)
			sel = 0;
		else
			sel = max(0, min(count - 1, sel + move));
	}
	if (pressed & XINPUT_GAMEPAD_Y) {
		settings = SettingsLoad();
		settingsRow = 0;
		settingsOpen = true;
	} else if ((pressed & XINPUT_GAMEPAD_A) && count) {
		FinishMenu(MENU_PLAY);
	} else if (pressed & XINPUT_GAMEPAD_BACK) {
		FinishMenu(MENU_QUIT);
	}
}

}  // namespace

bool UiInit() {
	InitializeCriticalSection(&stateLock);
	menuDone = CreateEvent(NULL, FALSE, FALSE, NULL);
	Direct3D* d3d = Direct3DCreate9(D3D_SDK_VERSION);
	if (!d3d)
		return false;
	D3DPRESENT_PARAMETERS pp;
	ZeroMemory(&pp, sizeof(pp));
	pp.BackBufferWidth = 1280;
	pp.BackBufferHeight = 720;
	pp.BackBufferFormat = D3DFMT_X8R8G8B8;
	pp.BackBufferCount = 1;
	pp.MultiSampleType = D3DMULTISAMPLE_NONE;
	pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
	pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
	if (FAILED(d3d->CreateDevice(0, D3DDEVTYPE_HAL, nullptr, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device)))
		return false;

	static const D3DVERTEXELEMENT9 elements[] = {
		{ 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
		{ 0, 8, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
		D3DDECL_END()
	};
	if (FAILED(device->CreateVertexDeclaration(elements, &declaration)))
		return false;
	ID3DXBuffer* code = Compile(vsSource, "vs_3_0");
	if (!code || FAILED(device->CreateVertexShader((const DWORD*)code->GetBufferPointer(), &vertexShader)))
		return false;
	code->Release();
	code = Compile(psSource, "ps_3_0");
	if (!code || FAILED(device->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &pixelShader)))
		return false;
	code->Release();
	code = Compile(overlaySource, "ps_3_0");
	if (!code || FAILED(device->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &overlayShader)))
		return false;
	code->Release();
	code = Compile(yuvSource, "ps_3_0");
	if (!code || FAILED(device->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &yuvShader)))
		return false;
	code->Release();
	for (int i = 0; i < 2; i++)
		if (FAILED(device->CreateTexture(CANVAS_W, CANVAS_H, 1, 0, D3DFMT_LIN_A8R8G8B8, 0, &textures[i], nullptr)))
			return false;

	device->SetRenderState(D3DRS_HALFPIXELOFFSET, TRUE);
	device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
	device->SetRenderState(D3DRS_ZENABLE, FALSE);
	device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
	return true;
}

namespace {

void CopyPlane(D3DTexture* texture, const unsigned char* source, int pitch, int width, int height) {
	D3DLOCKED_RECT locked;
	if (FAILED(texture->LockRect(0, &locked, nullptr, 0)))
		return;
	for (int y = 0; y < height; y++)
		memcpy((BYTE*)locked.pBits + y * locked.Pitch, source + y * pitch, width);
	texture->UnlockRect(0);
}

// Uploads the newest decoded picture when there is one, returns false while there's no video yet
bool UploadVideo() {
	VideoFrame frame;
	if (!VideoLockFrame(frame, videoNumber))
		return videoSet >= 0;
	if (frame.width != videoWidth || frame.height != videoHeight) {
		for (int set = 0; set < 2; set++)
			for (int plane = 0; plane < 3; plane++) {
				if (videoTextures[set][plane])
					videoTextures[set][plane]->Release();
				int divisor = plane ? 2 : 1;
				device->CreateTexture(frame.width / divisor, frame.height / divisor, 1, 0, D3DFMT_LIN_L8, 0,
					&videoTextures[set][plane], nullptr);
			}
		videoWidth = frame.width;
		videoHeight = frame.height;
		videoSet = -1;
		videoNumber = 0;
	}
	if (frame.number != videoNumber) {
		int set = videoSet < 0 ? 0 : videoSet ^ 1;
		for (int plane = 0; plane < 3; plane++) {
			int divisor = plane ? 2 : 1;
			if (videoTextures[set][plane])
				CopyPlane(videoTextures[set][plane], frame.planes[plane], frame.pitches[plane], frame.width / divisor,
					frame.height / divisor);
		}
		videoSet = set;
		videoNumber = frame.number;
		videoFullRange = frame.fullRange;
		videoBt601 = frame.bt601;
	}
	VideoUnlockFrame();
	return videoSet >= 0;
}

void SetSampling(int sampler, D3DTEXTUREFILTERTYPE filter) {
	device->SetSamplerState(sampler, D3DSAMP_MINFILTER, filter);
	device->SetSamplerState(sampler, D3DSAMP_MAGFILTER, filter);
	device->SetSamplerState(sampler, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
	device->SetSamplerState(sampler, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
	device->SetSamplerState(sampler, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
}

}  // namespace

void UiFrame() {
	static DWORD lastFrame;
	DWORD now = Ms();
	if (lastFrame && videoSet >= 0)
		VideoNoteRender(now - lastFrame);
	lastFrame = now;
	// Textures written now were last drawn two frames ago, wait until the GPU is done with them
	device->BlockUntilIdle();
	bool video = UploadVideo();
	D3DTexture* texture = nullptr;
	OverlayView view = OverlayGetView();
	bool overlay = video && g_streaming && (view.menu || view.keyboard || CursorHint(view));
	if (!video || overlay) {
		if (overlay)
			DrawOverlay(view);
		else
			DrawCanvas();
		texture = textures[nextTexture];
		nextTexture ^= 1;
		D3DLOCKED_RECT locked;
		if (SUCCEEDED(texture->LockRect(0, &locked, nullptr, 0))) {
			for (int y = 0; y < CANVAS_H; y++)
				memcpy((BYTE*)locked.pBits + y * locked.Pitch, canvas + y * CANVAS_W, CANVAS_W * 4);
			texture->UnlockRect(0);
		}
	}

	Vertex quad[4] = {
		{ -1, 1, 0, 0 }, { 1, 1, 1, 0 }, { -1, -1, 0, 1 }, { 1, -1, 1, 1 },
	};
	device->Clear(0, nullptr, D3DCLEAR_TARGET, video ? 0xFF000000 : BACKGROUND, 1.0f, 0);
	device->SetVertexDeclaration(declaration);
	device->SetVertexShader(vertexShader);
	if (video) {
		device->SetPixelShader(yuvShader);
		SetYuvConstants();
		for (int plane = 0; plane < 3; plane++) {
			SetSampling(plane, D3DTEXF_LINEAR);
			device->SetTexture(plane, videoTextures[videoSet][plane]);
		}
	} else {
		// Nearest filtering keeps the font sharp at exactly 2x
		SetSampling(0, D3DTEXF_POINT);
		device->SetPixelShader(pixelShader);
		device->SetTexture(0, texture);
	}
	device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Vertex));
	if (overlay) {
		// The menu, keyboard and cursor over the picture
		SetSampling(0, D3DTEXF_POINT);
		device->SetPixelShader(overlayShader);
		device->SetTexture(0, texture);
		device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
		device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
		device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
		device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Vertex));
		device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
	}
	device->Present(nullptr, nullptr, nullptr, nullptr);
}

void UiSetStatus(const char* text) {
	EnterCriticalSection(&stateLock);
	strncpy(status, text, sizeof(status) - 1);
	status[sizeof(status) - 1] = 0;
	LeaveCriticalSection(&stateLock);
}

void UiShowCode(const char* url, const char* text) {
	EnterCriticalSection(&stateLock);
	strncpy(codeUrl, url, sizeof(codeUrl) - 1);
	codeUrl[sizeof(codeUrl) - 1] = 0;
	strncpy(code, text, sizeof(code) - 1);
	code[sizeof(code) - 1] = 0;
	LeaveCriticalSection(&stateLock);
}

void UiHideCode() {
	EnterCriticalSection(&stateLock);
	code[0] = 0;
	codeUrl[0] = 0;
	LeaveCriticalSection(&stateLock);
}

MenuResult UiChooseGame(const std::vector<Game>* library, const std::vector<Game>* all, bool loaded) {
	lists[0] = library;
	lists[1] = all;
	allLoaded = loaded;
	MenuResult result;
	// An empty library opens on all games
	if (tab == 0 && library && library->empty()) {
		tab = 1;
		if (!loaded) {
			result.action = MENU_LOAD_ALL;
			return result;
		}
	}
	settingsOpen = false;
	menuResult = MenuResult();
	ResetEvent(menuDone);
	menuActive = true;
	WaitForSingleObject(menuDone, INFINITE);
	return menuResult;
}

bool UiMenuActive() {
	return menuActive;
}

void UiInput(const XINPUT_GAMEPAD& pad) {
	// The left stick and triggers act as the d-pad and page keys
	WORD buttons = pad.wButtons;
	const SHORT dead = 16000;
	if (pad.sThumbLY > dead)
		buttons |= XINPUT_GAMEPAD_DPAD_UP;
	if (pad.sThumbLY < -dead)
		buttons |= XINPUT_GAMEPAD_DPAD_DOWN;
	if (pad.sThumbLX > dead && settingsOpen)
		buttons |= XINPUT_GAMEPAD_DPAD_RIGHT;
	if (pad.sThumbLX < -dead && settingsOpen)
		buttons |= XINPUT_GAMEPAD_DPAD_LEFT;
	if (pad.bLeftTrigger > 128)
		buttons |= XINPUT_GAMEPAD_DPAD_LEFT;
	if (pad.bRightTrigger > 128)
		buttons |= XINPUT_GAMEPAD_DPAD_RIGHT;
	DWORD now = Ms();
	WORD pressed = buttons & ~lastButtons;
	if (buttons != lastButtons) {
		pressedAt = repeatedAt = now;
	} else if (buttons && now - pressedAt >= REPEAT_DELAY_MS && now - repeatedAt >= REPEAT_MS) {
		// Only movement repeats
		pressed = buttons & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT |
			XINPUT_GAMEPAD_DPAD_RIGHT);
		repeatedAt = now;
	}
	lastButtons = buttons;
	if (!menuActive || !pressed)
		return;
	if (settingsOpen)
		SettingsInput(pressed);
	else
		ListInput(pressed);
}
