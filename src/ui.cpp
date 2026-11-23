#include "ui.h"
#include "platform.h"
#include "video.h"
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

struct Vertex { float x, y, u, v; };

D3DDevice* device;
D3DVertexDeclaration* declaration;
D3DVertexShader* vertexShader;
D3DPixelShader* pixelShader;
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

const char vsSource[] =
	"struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };\n"
	"V main(V v) { return v; }\n";
const char psSource[] =
	"sampler canvas : register(s0);\n"
	"float4 main(float2 uv : TEXCOORD0) : COLOR { return float4(tex2D(canvas, uv).rgb, 1); }\n";

// Limited range BT.709 to RGB, the stream's colour space
const char yuvSource[] =
	"sampler y : register(s0);\n"
	"sampler u : register(s1);\n"
	"sampler v : register(s2);\n"
	"float4 main(float2 uv : TEXCOORD0) : COLOR {\n"
	"  float Y = (tex2D(y, uv).r - 0.0625) * 1.164;\n"
	"  float U = tex2D(u, uv).r - 0.5;\n"
	"  float V = tex2D(v, uv).r - 0.5;\n"
	"  return float4(Y + 1.793 * V, Y - 0.213 * U - 0.533 * V, Y + 2.112 * U, 1);\n"
	"}\n";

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

void DrawCanvas() {
	Fill(0, 0, CANVAS_W, CANVAS_H, BACKGROUND);
	Text(12, 10, "gfn360", ACCENT, 2);
	Text(92, 14, "GeForce NOW for Xbox 360, milestone 3", DIM, 1);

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

}  // namespace

bool UiInit() {
	InitializeCriticalSection(&stateLock);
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
	if (!video) {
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
