#include "draw.h"
#include "platform.h"
#include "ui_fonts.h"
#include <d3dx9.h>
#include <math.h>
#include <string.h>
#include <vector>

namespace Draw {
namespace {

const float DESIGN_WIDTH = 1920;

struct ShapeVertex {
	float x, y;              // clip space
	float localX, localY;    // screen pixels from the shape's center, along its own axes
	float halfX, halfY;      // half the shape's size in screen pixels
	float radius, border, soft, unused;
	float fill[4];
	float edge[4];
	float u, v;              // pictures only
};
struct TextVertex {
	float x, y, u, v;
	float color[4];
};

// Rounded box distance: negative inside. Anti-aliased over about a pixel, or over soft pixels for glows.
const char shapeVs[] =
	"struct V { float4 pos : POSITION; float2 local : TEXCOORD0; float2 extent : TEXCOORD1; float4 p : TEXCOORD2;\n"
	"  float4 fill : TEXCOORD3; float4 edge : TEXCOORD4; float2 uv : TEXCOORD5; };\n"
	"V main(V v) { return v; }\n";
const char shapePs[] =
	"float4 main(float2 local : TEXCOORD0, float2 extent : TEXCOORD1, float4 p : TEXCOORD2, float4 fill : TEXCOORD3,\n"
	"    float4 edge : TEXCOORD4) : COLOR {\n"
	"  float2 q = abs(local) - extent + p.x;\n"
	"  float d = length(max(q, 0)) + min(max(q.x, q.y), 0) - p.x;\n"
	"  float a = saturate(0.5 - d / max(p.z, 1.0));\n"
	"  float4 c = fill;\n"
	"  if (p.y > 0) c = lerp(edge, fill, saturate(0.5 - (d + p.y)));\n"
	"  return float4(c.rgb, c.a * a);\n"
	"}\n";
const char imagePs[] =
	"sampler picture : register(s0);\n"
	"float4 main(float2 local : TEXCOORD0, float2 extent : TEXCOORD1, float4 p : TEXCOORD2, float4 fill : TEXCOORD3,\n"
	"    float4 edge : TEXCOORD4, float2 uv : TEXCOORD5) : COLOR {\n"
	"  float2 q = abs(local) - extent + p.x;\n"
	"  float d = length(max(q, 0)) + min(max(q.x, q.y), 0) - p.x;\n"
	"  float a = saturate(0.5 - d);\n"
	"  float4 c = fill * tex2D(picture, uv);\n"
	"  return float4(c.rgb, c.a * a);\n"
	"}\n";
const char textVs[] =
	"struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; float4 color : TEXCOORD1; };\n"
	"V main(V v) { return v; }\n";
const char textPs[] =
	"sampler atlas : register(s0);\n"
	"float4 main(float2 uv : TEXCOORD0, float4 color : TEXCOORD1) : COLOR {\n"
	"  return float4(color.rgb, color.a * tex2D(atlas, uv).r);\n"
	"}\n";

D3DDevice* device;
D3DVertexDeclaration* shapeDecl;
D3DVertexDeclaration* textDecl;
D3DVertexShader* shapeVertexShader;
D3DVertexShader* textVertexShader;
D3DPixelShader* shapePixelShader;
D3DPixelShader* textPixelShader;
D3DPixelShader* imagePixelShader;
D3DTexture* imageTexture;    // the picture of the batched IMAGE vertices
float opacity = 1;
D3DTexture* atlas;
int atlasWidth = 1024, atlasHeight;

struct GlyphPlace { float u0, v0, u1, v1; };
std::vector<GlyphPlace> places;    // per glyph in UI_GLYPH_DATA

float scale = 1, backWidth = 1280, backHeight = 720;

// Vertices waiting to be drawn, all of one kind. Kept small: DrawPrimitiveUP copies them into the command buffer.
enum Kind { NONE, SHAPES, TEXT, IMAGE };
Kind kind = NONE;
const int BATCH_QUADS = 96;
ShapeVertex shapes[BATCH_QUADS * 6];
TextVertex texts[BATCH_QUADS * 6];
int quads;

ID3DXBuffer* Compile(const char* source, const char* profile) {
	ID3DXBuffer* code = nullptr;
	ID3DXBuffer* errors = nullptr;
	HRESULT hr = D3DXCompileShader(source, (UINT)strlen(source), nullptr, nullptr, "main", profile, 0, &code, &errors,
		nullptr);
	if (errors) {
		Log("Draw shader: %s", (const char*)errors->GetBufferPointer());
		errors->Release();
	}
	return SUCCEEDED(hr) ? code : nullptr;
}

bool MakeVertexShader(const char* source, D3DVertexShader** shader) {
	ID3DXBuffer* code = Compile(source, "vs_3_0");
	bool ok = code && SUCCEEDED(device->CreateVertexShader((const DWORD*)code->GetBufferPointer(), shader));
	if (code)
		code->Release();
	return ok;
}

bool MakePixelShader(const char* source, D3DPixelShader** shader) {
	ID3DXBuffer* code = Compile(source, "ps_3_0");
	bool ok = code && SUCCEEDED(device->CreatePixelShader((const DWORD*)code->GetBufferPointer(), shader));
	if (code)
		code->Release();
	return ok;
}

void Color(float* out, DWORD c) {
	out[0] = ((c >> 16) & 255) / 255.0f;
	out[1] = ((c >> 8) & 255) / 255.0f;
	out[2] = (c & 255) / 255.0f;
	out[3] = (c >> 24) / 255.0f * opacity;
}

float ClipX(float px) { return px / backWidth * 2 - 1; }
float ClipY(float py) { return 1 - py / backHeight * 2; }

void Flush() {
	if (!quads)
		return;
	if (kind == SHAPES) {
		device->SetVertexDeclaration(shapeDecl);
		device->SetVertexShader(shapeVertexShader);
		device->SetPixelShader(shapePixelShader);
		device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, quads * 2, shapes, sizeof(ShapeVertex));
	} else if (kind == IMAGE) {
		device->SetVertexDeclaration(shapeDecl);
		device->SetVertexShader(shapeVertexShader);
		device->SetPixelShader(imagePixelShader);
		device->SetTexture(0, imageTexture);
		device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, quads * 2, shapes, sizeof(ShapeVertex));
	} else if (kind == TEXT) {
		device->SetVertexDeclaration(textDecl);
		device->SetVertexShader(textVertexShader);
		device->SetPixelShader(textPixelShader);
		device->SetTexture(0, atlas);
		device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, quads * 2, texts, sizeof(TextVertex));
	}
	quads = 0;
}

void Use(Kind k) {
	if (kind != k || quads == BATCH_QUADS) {
		Flush();
		kind = k;
	}
}

// Two triangles from four corners: 0 top left, 1 top right, 2 bottom left, 3 bottom right
template <typename V> void Quad(V* out, const V* c) {
	out[0] = c[0]; out[1] = c[1]; out[2] = c[2];
	out[3] = c[1]; out[4] = c[3]; out[5] = c[2];
}

// A shape whose center is at cx, cy (screen pixels), its own x axis along ux, uy
void PutShape(float cx, float cy, float ux, float uy, float halfX, float halfY, float radius, float border,
	DWORD borderColor, float soft, const DWORD* fill, const float* uv = nullptr) {
	if (!uv)
		Use(SHAPES);
	float e = soft * 0.5f + 1.5f;    // room for the anti-aliased or blurred edge
	float ex = halfX + e, ey = halfY + e;
	ShapeVertex c[4];
	static const float sx[4] = { -1, 1, -1, 1 }, sy[4] = { -1, -1, 1, 1 };
	for (int i = 0; i < 4; i++) {
		float lx = sx[i] * ex, ly = sy[i] * ey;
		c[i].x = ClipX(cx + lx * ux - ly * uy);
		c[i].y = ClipY(cy + lx * uy + ly * ux);
		c[i].localX = lx;
		c[i].localY = ly;
		c[i].halfX = halfX;
		c[i].halfY = halfY;
		c[i].radius = radius;
		c[i].border = border;
		c[i].soft = soft;
		c[i].unused = 0;
		Color(c[i].fill, fill[i]);
		Color(c[i].edge, borderColor);
		// Pictures: the edge margin maps a little outside u0-u1, clamped by the sampler
		c[i].u = uv ? uv[0] + (uv[2] - uv[0]) * (lx / halfX * 0.5f + 0.5f) : 0;
		c[i].v = uv ? uv[1] + (uv[3] - uv[1]) * (ly / halfY * 0.5f + 0.5f) : 0;
	}
	Quad(shapes + quads * 6, c);
	quads++;
}

// The glyph index for a code point in a style, '?' when it isn't baked
int GlyphIndex(int font, unsigned int cp) {
	int first = UI_FONT_STYLE_DATA[font].firstGlyph;
	if (cp >= 32 && cp < 127)
		return first + (int)(cp - 32);
	for (int i = 95; i < UI_GLYPHS_PER_STYLE; i++)
		if (UI_GLYPH_DATA[first + i].codepoint == cp)
			return first + i;
	return first + ('?' - 32);
}

// Next UTF-8 code point
unsigned int Next(const char*& s) {
	unsigned char c = (unsigned char)*s++;
	if (c < 0x80)
		return c;
	int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
	unsigned int cp = c & (0x3F >> extra);
	while (extra-- && (*s & 0xC0) == 0x80)
		cp = (cp << 6) | (*s++ & 0x3F);
	return cp;
}

// Where the baseline sits in a line box 1.2 x the size tall, like the design's text boxes
float Baseline(int font) {
	const UiFontStyleData& f = UI_FONT_STYLE_DATA[font];
	return (1.2f * f.size - (f.ascent + f.descent)) * 0.5f + f.ascent;
}

}  // namespace

Box::Box(float x_, float y_, float w_, float h_, DWORD color, float radius_)
	: x(x_), y(y_), w(w_), h(h_), radius(radius_), border(0), borderColor(0), soft(0) {
	fill[0] = fill[1] = fill[2] = fill[3] = color;
}
Box& Box::Vertical(DWORD top, DWORD bottom) { fill[0] = fill[1] = top; fill[2] = fill[3] = bottom; return *this; }
Box& Box::Horizontal(DWORD left, DWORD right) { fill[0] = fill[2] = left; fill[1] = fill[3] = right; return *this; }
Box& Box::Diagonal(DWORD a, DWORD b) {
	// The other two corners halfway, per channel
	DWORD mid = 0;
	for (int shift = 0; shift < 32; shift += 8)
		mid |= ((((a >> shift) & 255) + ((b >> shift) & 255)) / 2) << shift;
	fill[0] = a; fill[1] = fill[2] = mid; fill[3] = b;
	return *this;
}
Box& Box::Outline(float width, DWORD color) { border = width; borderColor = color; return *this; }
Box& Box::Soft(float pixels) { soft = pixels; return *this; }

bool Init(D3DDevice* d) {
	device = d;
	static const D3DVERTEXELEMENT9 shapeElements[] = {
		{ 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
		{ 0, 8, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
		{ 0, 16, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1 },
		{ 0, 24, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 2 },
		{ 0, 40, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 3 },
		{ 0, 56, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 4 },
		{ 0, 72, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 5 },
		D3DDECL_END()
	};
	static const D3DVERTEXELEMENT9 textElements[] = {
		{ 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
		{ 0, 8, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
		{ 0, 16, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1 },
		D3DDECL_END()
	};
	if (FAILED(device->CreateVertexDeclaration(shapeElements, &shapeDecl)) ||
		FAILED(device->CreateVertexDeclaration(textElements, &textDecl)))
		return false;
	if (!MakeVertexShader(shapeVs, &shapeVertexShader) || !MakePixelShader(shapePs, &shapePixelShader) ||
		!MakeVertexShader(textVs, &textVertexShader) || !MakePixelShader(textPs, &textPixelShader) ||
		!MakePixelShader(imagePs, &imagePixelShader))
		return false;

	// Shelf-pack every glyph into one texture, a pixel apart
	int count = UI_FONT_STYLES * UI_GLYPHS_PER_STYLE;
	std::vector<int> px(count), py(count);
	int x = 1, y = 1, shelf = 0;
	for (int i = 0; i < count; i++) {
		const UiGlyphData& g = UI_GLYPH_DATA[i];
		if (x + g.width + 1 > atlasWidth) {
			x = 1;
			y += shelf + 1;
			shelf = 0;
		}
		px[i] = x;
		py[i] = y;
		x += g.width + 1;
		if (g.height > shelf)
			shelf = g.height;
	}
	atlasHeight = (y + shelf + 1 + 31) & ~31;
	if (FAILED(device->CreateTexture(atlasWidth, atlasHeight, 1, 0, D3DFMT_LIN_L8, 0, &atlas, nullptr)))
		return false;
	D3DLOCKED_RECT locked;
	if (FAILED(atlas->LockRect(0, &locked, nullptr, 0)))
		return false;
	for (int row = 0; row < atlasHeight; row++)
		memset((BYTE*)locked.pBits + row * locked.Pitch, 0, atlasWidth);
	places.resize(count);
	for (int i = 0; i < count; i++) {
		const UiGlyphData& g = UI_GLYPH_DATA[i];
		for (int row = 0; row < g.height; row++)
			memcpy((BYTE*)locked.pBits + (py[i] + row) * locked.Pitch + px[i], UI_GLYPH_PIXELS + g.offset + row * g.width,
				g.width);
		places[i].u0 = (float)px[i] / atlasWidth;
		places[i].v0 = (float)py[i] / atlasHeight;
		places[i].u1 = (float)(px[i] + g.width) / atlasWidth;
		places[i].v1 = (float)(py[i] + g.height) / atlasHeight;
	}
	atlas->UnlockRect(0);
	Log("Draw: %d glyphs in a %dx%d texture", count, atlasWidth, atlasHeight);
	return true;
}

void Begin(int width, int height) {
	backWidth = (float)width;
	backHeight = (float)height;
	scale = width / DESIGN_WIDTH;
	kind = NONE;
	quads = 0;
	opacity = 1;
	device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
	device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
	device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
	device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
	device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
	device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
	device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
	device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
}

void End() {
	Flush();
	kind = NONE;
	device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
}

void SetOpacity(float o) {
	opacity = o < 0 ? 0 : o > 1 ? 1 : o;
}

void Image(D3DTexture* texture, float x, float y, float w, float h, float radius, float u0, float v0, float u1,
	float v1, DWORD tint) {
	if (!texture)
		return;
	if (kind != IMAGE || imageTexture != texture || quads == BATCH_QUADS) {
		Flush();
		kind = IMAGE;
		imageTexture = texture;
	}
	float halfX = w * 0.5f * scale, halfY = h * 0.5f * scale, r = radius * scale;
	if (r > halfX)
		r = halfX;
	if (r > halfY)
		r = halfY;
	DWORD fill[4] = { tint, tint, tint, tint };
	float uv[4] = { u0, v0, u1, v1 };
	PutShape((x + w * 0.5f) * scale, (y + h * 0.5f) * scale, 1, 0, halfX, halfY, r, 0, 0, 0, fill, uv);
}

void Cover(D3DTexture* texture, float w, float h, float& u0, float& v0, float& u1, float& v1) {
	u0 = v0 = 0;
	u1 = v1 = 1;
	D3DSURFACE_DESC desc;
	if (!texture || FAILED(texture->GetLevelDesc(0, &desc)) || !desc.Width || !desc.Height)
		return;
	float picture = (float)desc.Width / desc.Height, box = w / h;
	if (picture > box) {
		float keep = box / picture;
		u0 = (1 - keep) * 0.5f;
		u1 = 1 - u0;
	} else {
		float keep = picture / box;
		v0 = (1 - keep) * 0.5f;
		v1 = 1 - v0;
	}
}

void Shape(const Box& b) {
	float halfX = b.w * 0.5f * scale, halfY = b.h * 0.5f * scale;
	float radius = b.radius * scale;
	if (radius > halfX)
		radius = halfX;
	if (radius > halfY)
		radius = halfY;
	float border = b.border > 0 ? (b.border * scale < 1 ? 1 : b.border * scale) : 0;
	PutShape((b.x + b.w * 0.5f) * scale, (b.y + b.h * 0.5f) * scale, 1, 0, halfX, halfY, radius, border, b.borderColor,
		b.soft * scale, b.fill);
}

void Rect(float x, float y, float w, float h, DWORD color, float radius) {
	Shape(Box(x, y, w, h, color, radius));
}

void Circle(float cx, float cy, float r, DWORD color) {
	Shape(Box(cx - r, cy - r, 2 * r, 2 * r, color, r));
}

void Ring(float cx, float cy, float r, float width, DWORD color) {
	Shape(Box(cx - r, cy - r, 2 * r, 2 * r, color & 0x00FFFFFF, r).Outline(width, color));
}

void Line(float x0, float y0, float x1, float y1, float width, DWORD start, DWORD end) {
	float dx = (x1 - x0) * scale, dy = (y1 - y0) * scale;
	float length = sqrtf(dx * dx + dy * dy);
	if (length < 0.01f)
		return;
	float ux = dx / length, uy = dy / length, half = width * 0.5f * scale;
	DWORD fill[4] = { start, end, start, end };
	PutShape((x0 + x1) * 0.5f * scale, (y0 + y1) * 0.5f * scale, ux, uy, length * 0.5f + half, half, half, 0, 0, 0,
		fill);
}

int FontSize(Font font) {
	return UI_FONT_STYLE_DATA[font].size;
}

float Text(float x, float y, Font font, const char* text, DWORD color, float spacing) {
	float pen = x * scale;
	float base = floorf((y + Baseline(font)) * scale + 0.5f);
	float rgba[4];
	Color(rgba, color);
	while (*text) {
		int index = GlyphIndex(font, Next(text));
		const UiGlyphData& g = UI_GLYPH_DATA[index];
		if (g.width && g.height) {
			Use(TEXT);
			float left = floorf(pen + g.left * scale + 0.5f), top = base - g.top * scale;
			float right = left + g.width * scale, bottom = top + g.height * scale;
			const GlyphPlace& p = places[index];
			TextVertex c[4] = {
				{ ClipX(left), ClipY(top), p.u0, p.v0 }, { ClipX(right), ClipY(top), p.u1, p.v0 },
				{ ClipX(left), ClipY(bottom), p.u0, p.v1 }, { ClipX(right), ClipY(bottom), p.u1, p.v1 },
			};
			for (int i = 0; i < 4; i++)
				memcpy(c[i].color, rgba, sizeof(rgba));
			Quad(texts + quads * 6, c);
			quads++;
		}
		pen += (g.advance + spacing) * scale;
	}
	return pen / scale;
}

void TextMiddle(float x, float y, float width, Font font, const char* text, DWORD color, float spacing) {
	// The line box top that puts the middle of a capital H on y
	int cap = UI_GLYPH_DATA[GlyphIndex(font, 'H')].top;
	Text(x + (width - TextWidth(font, text, spacing)) * 0.5f, y + cap * 0.5f - Baseline(font), font, text, color, spacing);
}

float TextWidth(Font font, const char* text, float spacing) {
	float width = 0;
	int count = 0;
	while (*text) {
		width += UI_GLYPH_DATA[GlyphIndex(font, Next(text))].advance + spacing;
		count++;
	}
	return count ? width - spacing : 0;
}

std::string Fit(Font font, const std::string& text, float width, float spacing) {
	if (TextWidth(font, text.c_str(), spacing) <= width)
		return text;
	const char* ellipsis = "\xE2\x80\xA6";
	std::string cut = text;
	while (!cut.empty()) {
		// Drop one UTF-8 character
		size_t at = cut.size() - 1;
		while (at > 0 && (cut[at] & 0xC0) == 0x80)
			at--;
		cut.erase(at);
		while (!cut.empty() && cut[cut.size() - 1] == ' ')
			cut.erase(cut.size() - 1);
		if (TextWidth(font, (cut + ellipsis).c_str(), spacing) <= width)
			return cut + ellipsis;
	}
	return ellipsis;
}

void TextCentered(float x, float y, float width, Font font, const char* text, DWORD color, float spacing) {
	Text(x + (width - TextWidth(font, text, spacing)) * 0.5f, y, font, text, color, spacing);
}

void TextRight(float right, float y, Font font, const char* text, DWORD color, float spacing) {
	Text(right - TextWidth(font, text, spacing), y, font, text, color, spacing);
}

float TextWrapped(float x, float y, float width, Font font, const char* text, DWORD color, float lineHeight) {
	if (lineHeight <= 0)
		lineHeight = FontSize(font) * 1.35f;
	std::string line, word;
	const char* p = text;
	for (;;) {
		char c = *p;
		if (c == ' ' || c == 0 || c == '\n') {
			std::string candidate = line.empty() ? word : line + " " + word;
			if (!line.empty() && TextWidth(font, candidate.c_str()) > width) {
				Text(x, y, font, line.c_str(), color);
				y += lineHeight;
				line = word;
			} else {
				line = candidate;
			}
			word.clear();
			if (c == '\n') {
				Text(x, y, font, line.c_str(), color);
				y += lineHeight;
				line.clear();
			}
			if (c == 0)
				break;
		} else {
			word += c;
		}
		p++;
	}
	if (!line.empty()) {
		Text(x, y, font, line.c_str(), color);
		y += lineHeight;
	}
	return y;
}

}  // namespace Draw
