// ft_gl_text.cpp - see ft_gl_text.h.
//
// The glyph table is the public-domain 8x8 "basic" font (ASCII 32..126): one
// byte per row, top row first, bit 0 is the leftmost pixel.
#include "ft_gl_text.h"

#include <cstddef>
#include <cstring>

#include "ft_log.h"
#include "linux/linux_private.h"

namespace {

const uint8_t kFont[95][8] = {
	{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // space
	{0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00}, // !
	{0x36,0x36,0x00,0x00,0x00,0x00,0x00,0x00}, // "
	{0x36,0x36,0x7F,0x36,0x7F,0x36,0x36,0x00}, // #
	{0x0C,0x3E,0x03,0x1E,0x30,0x1F,0x0C,0x00}, // $
	{0x00,0x63,0x33,0x18,0x0C,0x66,0x63,0x00}, // %
	{0x1C,0x36,0x1C,0x6E,0x3B,0x33,0x6E,0x00}, // &
	{0x06,0x06,0x03,0x00,0x00,0x00,0x00,0x00}, // '
	{0x18,0x0C,0x06,0x06,0x06,0x0C,0x18,0x00}, // (
	{0x06,0x0C,0x18,0x18,0x18,0x0C,0x06,0x00}, // )
	{0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, // *
	{0x00,0x0C,0x0C,0x3F,0x0C,0x0C,0x00,0x00}, // +
	{0x00,0x00,0x00,0x00,0x00,0x0C,0x0C,0x06}, // ,
	{0x00,0x00,0x00,0x3F,0x00,0x00,0x00,0x00}, // -
	{0x00,0x00,0x00,0x00,0x00,0x0C,0x0C,0x00}, // .
	{0x60,0x30,0x18,0x0C,0x06,0x03,0x01,0x00}, // /
	{0x3E,0x63,0x73,0x7B,0x6F,0x67,0x3E,0x00}, // 0
	{0x0C,0x0E,0x0C,0x0C,0x0C,0x0C,0x3F,0x00}, // 1
	{0x1E,0x33,0x30,0x1C,0x06,0x33,0x3F,0x00}, // 2
	{0x1E,0x33,0x30,0x1C,0x30,0x33,0x1E,0x00}, // 3
	{0x38,0x3C,0x36,0x33,0x7F,0x30,0x78,0x00}, // 4
	{0x3F,0x03,0x1F,0x30,0x30,0x33,0x1E,0x00}, // 5
	{0x1C,0x06,0x03,0x1F,0x33,0x33,0x1E,0x00}, // 6
	{0x3F,0x33,0x30,0x18,0x0C,0x0C,0x0C,0x00}, // 7
	{0x1E,0x33,0x33,0x1E,0x33,0x33,0x1E,0x00}, // 8
	{0x1E,0x33,0x33,0x3E,0x30,0x18,0x0E,0x00}, // 9
	{0x00,0x0C,0x0C,0x00,0x00,0x0C,0x0C,0x00}, // :
	{0x00,0x0C,0x0C,0x00,0x00,0x0C,0x0C,0x06}, // ;
	{0x18,0x0C,0x06,0x03,0x06,0x0C,0x18,0x00}, // <
	{0x00,0x00,0x3F,0x00,0x00,0x3F,0x00,0x00}, // =
	{0x06,0x0C,0x18,0x30,0x18,0x0C,0x06,0x00}, // >
	{0x1E,0x33,0x30,0x18,0x0C,0x00,0x0C,0x00}, // ?
	{0x3E,0x63,0x7B,0x7B,0x7B,0x03,0x1E,0x00}, // @
	{0x0C,0x1E,0x33,0x33,0x3F,0x33,0x33,0x00}, // A
	{0x3F,0x66,0x66,0x3E,0x66,0x66,0x3F,0x00}, // B
	{0x3C,0x66,0x03,0x03,0x03,0x66,0x3C,0x00}, // C
	{0x1F,0x36,0x66,0x66,0x66,0x36,0x1F,0x00}, // D
	{0x7F,0x46,0x16,0x1E,0x16,0x46,0x7F,0x00}, // E
	{0x7F,0x46,0x16,0x1E,0x16,0x06,0x0F,0x00}, // F
	{0x3C,0x66,0x03,0x03,0x73,0x66,0x7C,0x00}, // G
	{0x33,0x33,0x33,0x3F,0x33,0x33,0x33,0x00}, // H
	{0x1E,0x0C,0x0C,0x0C,0x0C,0x0C,0x1E,0x00}, // I
	{0x78,0x30,0x30,0x30,0x33,0x33,0x1E,0x00}, // J
	{0x67,0x66,0x36,0x1E,0x36,0x66,0x67,0x00}, // K
	{0x0F,0x06,0x06,0x06,0x46,0x66,0x7F,0x00}, // L
	{0x63,0x77,0x7F,0x7F,0x6B,0x63,0x63,0x00}, // M
	{0x63,0x67,0x6F,0x7B,0x73,0x63,0x63,0x00}, // N
	{0x1C,0x36,0x63,0x63,0x63,0x36,0x1C,0x00}, // O
	{0x3F,0x66,0x66,0x3E,0x06,0x06,0x0F,0x00}, // P
	{0x1E,0x33,0x33,0x33,0x3B,0x1E,0x38,0x00}, // Q
	{0x3F,0x66,0x66,0x3E,0x36,0x66,0x67,0x00}, // R
	{0x1E,0x33,0x07,0x0E,0x38,0x33,0x1E,0x00}, // S
	{0x3F,0x2D,0x0C,0x0C,0x0C,0x0C,0x1E,0x00}, // T
	{0x33,0x33,0x33,0x33,0x33,0x33,0x3F,0x00}, // U
	{0x33,0x33,0x33,0x33,0x33,0x1E,0x0C,0x00}, // V
	{0x63,0x63,0x63,0x6B,0x7F,0x77,0x63,0x00}, // W
	{0x63,0x63,0x36,0x1C,0x1C,0x36,0x63,0x00}, // X
	{0x33,0x33,0x33,0x1E,0x0C,0x0C,0x1E,0x00}, // Y
	{0x7F,0x63,0x31,0x18,0x4C,0x66,0x7F,0x00}, // Z
	{0x1E,0x06,0x06,0x06,0x06,0x06,0x1E,0x00}, // [
	{0x03,0x06,0x0C,0x18,0x30,0x60,0x40,0x00}, // backslash
	{0x1E,0x18,0x18,0x18,0x18,0x18,0x1E,0x00}, // ]
	{0x08,0x1C,0x36,0x63,0x00,0x00,0x00,0x00}, // ^
	{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF}, // _
	{0x0C,0x0C,0x18,0x00,0x00,0x00,0x00,0x00}, // `
	{0x00,0x00,0x1E,0x30,0x3E,0x33,0x6E,0x00}, // a
	{0x07,0x06,0x06,0x3E,0x66,0x66,0x3B,0x00}, // b
	{0x00,0x00,0x1E,0x33,0x03,0x33,0x1E,0x00}, // c
	{0x38,0x30,0x30,0x3E,0x33,0x33,0x6E,0x00}, // d
	{0x00,0x00,0x1E,0x33,0x3F,0x03,0x1E,0x00}, // e
	{0x1C,0x36,0x06,0x0F,0x06,0x06,0x0F,0x00}, // f
	{0x00,0x00,0x6E,0x33,0x33,0x3E,0x30,0x1F}, // g
	{0x07,0x06,0x36,0x6E,0x66,0x66,0x67,0x00}, // h
	{0x0C,0x00,0x0E,0x0C,0x0C,0x0C,0x1E,0x00}, // i
	{0x30,0x00,0x30,0x30,0x30,0x33,0x33,0x1E}, // j
	{0x07,0x06,0x66,0x36,0x1E,0x36,0x67,0x00}, // k
	{0x0E,0x0C,0x0C,0x0C,0x0C,0x0C,0x1E,0x00}, // l
	{0x00,0x00,0x33,0x7F,0x7F,0x6B,0x63,0x00}, // m
	{0x00,0x00,0x1F,0x33,0x33,0x33,0x33,0x00}, // n
	{0x00,0x00,0x1E,0x33,0x33,0x33,0x1E,0x00}, // o
	{0x00,0x00,0x3B,0x66,0x66,0x3E,0x06,0x0F}, // p
	{0x00,0x00,0x6E,0x33,0x33,0x3E,0x30,0x78}, // q
	{0x00,0x00,0x3B,0x6E,0x66,0x06,0x0F,0x00}, // r
	{0x00,0x00,0x3E,0x03,0x1E,0x30,0x1F,0x00}, // s
	{0x08,0x0C,0x3E,0x0C,0x0C,0x2C,0x18,0x00}, // t
	{0x00,0x00,0x33,0x33,0x33,0x33,0x6E,0x00}, // u
	{0x00,0x00,0x33,0x33,0x33,0x1E,0x0C,0x00}, // v
	{0x00,0x00,0x63,0x6B,0x7F,0x7F,0x36,0x00}, // w
	{0x00,0x00,0x63,0x36,0x1C,0x36,0x63,0x00}, // x
	{0x00,0x00,0x33,0x33,0x33,0x3E,0x30,0x1F}, // y
	{0x00,0x00,0x3F,0x19,0x0C,0x26,0x3F,0x00}, // z
	{0x38,0x0C,0x0C,0x07,0x0C,0x0C,0x38,0x00}, // {
	{0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00}, // |
	{0x07,0x0C,0x0C,0x38,0x0C,0x0C,0x07,0x00}, // }
	{0x6E,0x3B,0x00,0x00,0x00,0x00,0x00,0x00}, // ~
};

constexpr int kGlyphs = 96;                 // 95 characters + one solid cell for rectangles
constexpr int kAtlasW = kGlyphs * 8;

// --- the few GL types and constants the renderer needs ------------------------
using GLenum = unsigned; using GLuint = unsigned; using GLint = int; using GLsizei = int;
using GLbitfield = unsigned; using GLboolean = unsigned char; using GLfloat = float;
using GLchar = char; using GLsizeiptr = std::ptrdiff_t;

constexpr GLenum GL_COLOR_BUFFER_BIT = 0x4000, GL_BLEND = 0x0BE2;
constexpr GLenum GL_SRC_ALPHA = 0x0302, GL_ONE_MINUS_SRC_ALPHA = 0x0303;
constexpr GLenum GL_TEXTURE_2D = 0x0DE1, GL_TEXTURE_MIN_FILTER = 0x2801, GL_TEXTURE_MAG_FILTER = 0x2800;
constexpr GLenum GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803, GL_NEAREST = 0x2600, GL_CLAMP_TO_EDGE = 0x812F;
constexpr GLenum GL_UNPACK_ALIGNMENT = 0x0CF5, GL_RED = 0x1903, GL_R8 = 0x8229, GL_UNSIGNED_BYTE = 0x1401, GL_FLOAT = 0x1406;
constexpr GLenum GL_ARRAY_BUFFER = 0x8892, GL_STREAM_DRAW = 0x88E0, GL_TRIANGLES = 0x0004;
constexpr GLenum GL_VERTEX_SHADER = 0x8B31, GL_FRAGMENT_SHADER = 0x8B30;
constexpr GLenum GL_COMPILE_STATUS = 0x8B81, GL_LINK_STATUS = 0x8B82, GL_INFO_LOG_LENGTH = 0x8B84;
constexpr GLenum GL_VENDOR = 0x1F00, GL_RENDERER = 0x1F01, GL_VERSION = 0x1F02, GL_SHADING_LANGUAGE_VERSION = 0x8B8C;
constexpr GLenum GL_PACK_ALIGNMENT = 0x0D05, GL_RGB = 0x1907;
constexpr GLenum GL_TEXTURE0 = 0x84C0, GL_DEPTH_TEST = 0x0B71, GL_CULL_FACE = 0x0B44;

struct Gl {
	const unsigned char* (*GetString)(GLenum);
	GLenum (*GetError)();
	void (*Viewport)(GLint, GLint, GLsizei, GLsizei);
	void (*ClearColor)(GLfloat, GLfloat, GLfloat, GLfloat);
	void (*Clear)(GLbitfield);
	void (*Enable)(GLenum);
	void (*Disable)(GLenum);
	void (*BlendFunc)(GLenum, GLenum);
	void (*GenTextures)(GLsizei, GLuint*);
	void (*BindTexture)(GLenum, GLuint);
	void (*TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*);
	void (*TexParameteri)(GLenum, GLenum, GLint);
	void (*PixelStorei)(GLenum, GLint);
	void (*ActiveTexture)(GLenum);
	GLuint (*CreateShader)(GLenum);
	void (*ShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*);
	void (*CompileShader)(GLuint);
	void (*GetShaderiv)(GLuint, GLenum, GLint*);
	void (*GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
	GLuint (*CreateProgram)();
	void (*AttachShader)(GLuint, GLuint);
	void (*LinkProgram)(GLuint);
	void (*GetProgramiv)(GLuint, GLenum, GLint*);
	void (*GetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
	void (*UseProgram)(GLuint);
	void (*DeleteShader)(GLuint);
	GLint (*GetUniformLocation)(GLuint, const GLchar*);
	void (*Uniform1i)(GLint, GLint);
	void (*Uniform2f)(GLint, GLfloat, GLfloat);
	void (*GenVertexArrays)(GLsizei, GLuint*);
	void (*BindVertexArray)(GLuint);
	void (*GenBuffers)(GLsizei, GLuint*);
	void (*BindBuffer)(GLenum, GLuint);
	void (*BufferData)(GLenum, GLsizeiptr, const void*, GLenum);
	void (*VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
	void (*EnableVertexAttribArray)(GLuint);
	void (*DrawArrays)(GLenum, GLint, GLsizei);
	void (*ReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*);
};
Gl g;

template <typename F> bool Load(F& fn, const char* name)
{
	fn = reinterpret_cast<F>(LinuxGl_GetProcAddress(name));
	if (!fn) FtLog::Get().Line("gl", "missing GL function %s", name);
	return fn != nullptr;
}

bool LoadAll()
{
	bool ok = true;
#define L(n) ok = Load(g.n, "gl" #n) && ok
	L(GetString); L(GetError); L(Viewport); L(ClearColor); L(Clear); L(Enable); L(Disable); L(BlendFunc);
	L(GenTextures); L(BindTexture); L(TexImage2D); L(TexParameteri); L(PixelStorei); L(ActiveTexture);
	L(CreateShader); L(ShaderSource); L(CompileShader); L(GetShaderiv); L(GetShaderInfoLog);
	L(CreateProgram); L(AttachShader); L(LinkProgram); L(GetProgramiv); L(GetProgramInfoLog); L(UseProgram);
	L(DeleteShader); L(GetUniformLocation); L(Uniform1i); L(Uniform2f);
	L(GenVertexArrays); L(BindVertexArray); L(GenBuffers); L(BindBuffer); L(BufferData);
	L(VertexAttribPointer); L(EnableVertexAttribArray); L(DrawArrays); L(ReadPixels);
#undef L
	return ok;
}

const char* kVertexSrc =
	"#version 330 core\n"
	"layout(location=0) in vec2 aPos;\n"
	"layout(location=1) in vec2 aUv;\n"
	"layout(location=2) in vec4 aCol;\n"
	"uniform vec2 uViewport;\n"
	"out vec2 vUv; out vec4 vCol;\n"
	"void main() {\n"
	"  vec2 n = aPos / uViewport * 2.0 - 1.0;\n"
	"  gl_Position = vec4(n.x, -n.y, 0.0, 1.0);\n"
	"  vUv = aUv; vCol = aCol;\n"
	"}\n";

const char* kFragmentSrc =
	"#version 330 core\n"
	"uniform sampler2D uAtlas;\n"
	"in vec2 vUv; in vec4 vCol;\n"
	"out vec4 oColor;\n"
	"void main() { oColor = vec4(vCol.rgb, vCol.a * texture(uAtlas, vUv).r); }\n";

unsigned Compile(GLenum type, const char* src, const char* what)
{
	const GLuint sh = g.CreateShader(type);
	g.ShaderSource(sh, 1, &src, nullptr);
	g.CompileShader(sh);
	GLint ok = 0;
	g.GetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[1024] = {};
		g.GetShaderInfoLog(sh, sizeof log - 1, nullptr, log);
		FtLog::Get().Line("gl", "%s shader failed to compile: %s", what, log);
		return 0;
	}
	return sh;
}

} // namespace

bool FtRenderer::Init()
{
	m_ok = false;
	if (!LoadAll()) { FtLog::Get().Line("gl", "renderer: GL entry points missing, drawing is off"); return false; }

	auto str = [](GLenum e) { const unsigned char* s = g.GetString(e); return std::string(s ? reinterpret_cast<const char*>(s) : "(null)"); };
	vendor = str(GL_VENDOR); renderer = str(GL_RENDERER); version = str(GL_VERSION); glsl = str(GL_SHADING_LANGUAGE_VERSION);

	const GLuint vs = Compile(GL_VERTEX_SHADER, kVertexSrc, "vertex");
	const GLuint fs = Compile(GL_FRAGMENT_SHADER, kFragmentSrc, "fragment");
	if (!vs || !fs) return false;
	m_prog = g.CreateProgram();
	g.AttachShader(m_prog, vs);
	g.AttachShader(m_prog, fs);
	g.LinkProgram(m_prog);
	GLint linked = 0;
	g.GetProgramiv(m_prog, GL_LINK_STATUS, &linked);
	g.DeleteShader(vs);
	g.DeleteShader(fs);
	if (!linked) {
		char log[1024] = {};
		g.GetProgramInfoLog(m_prog, sizeof log - 1, nullptr, log);
		FtLog::Get().Line("gl", "program failed to link: %s", log);
		return false;
	}
	m_uViewport = g.GetUniformLocation(m_prog, "uViewport");
	const GLint uAtlas = g.GetUniformLocation(m_prog, "uAtlas");

	// The atlas: 96 cells of 8x8, one byte per pixel. Cell 95 is solid.
	std::vector<uint8_t> atlas(static_cast<size_t>(kAtlasW) * 8, 0);
	for (int gi = 0; gi < kGlyphs; ++gi)
		for (int row = 0; row < 8; ++row)
			for (int col = 0; col < 8; ++col) {
				const bool on = gi == kGlyphs - 1 ? true : ((kFont[gi][row] >> col) & 1) != 0;
				atlas[static_cast<size_t>(row) * kAtlasW + static_cast<size_t>(gi * 8 + col)] = on ? 255 : 0;
			}
	g.GenTextures(1, &m_tex);
	g.ActiveTexture(GL_TEXTURE0);
	g.BindTexture(GL_TEXTURE_2D, m_tex);
	g.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
	g.TexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(GL_R8), kAtlasW, 8, 0, GL_RED, GL_UNSIGNED_BYTE, atlas.data());
	g.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(GL_NEAREST));
	g.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(GL_NEAREST));
	g.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(GL_CLAMP_TO_EDGE));
	g.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(GL_CLAMP_TO_EDGE));

	g.GenVertexArrays(1, &m_vao);
	g.BindVertexArray(m_vao);
	g.GenBuffers(1, &m_vbo);
	g.BindBuffer(GL_ARRAY_BUFFER, m_vbo);
	g.VertexAttribPointer(0, 2, GL_FLOAT, 0, sizeof(Vertex), reinterpret_cast<const void*>(offsetof(Vertex, x)));
	g.EnableVertexAttribArray(0);
	g.VertexAttribPointer(1, 2, GL_FLOAT, 0, sizeof(Vertex), reinterpret_cast<const void*>(offsetof(Vertex, u)));
	g.EnableVertexAttribArray(1);
	g.VertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, 1, sizeof(Vertex), reinterpret_cast<const void*>(offsetof(Vertex, r)));
	g.EnableVertexAttribArray(2);

	g.UseProgram(m_prog);
	g.Uniform1i(uAtlas, 0);

	const GLenum err = g.GetError();
	if (err != 0) FtLog::Get().Line("gl", "renderer init left GL error 0x%04X", err);
	m_ok = true;
	FtLog::Get().Line("gl", "renderer ready (vendor \"%s\", renderer \"%s\", version \"%s\", GLSL \"%s\")",
	                  vendor.c_str(), renderer.c_str(), version.c_str(), glsl.c_str());
	return true;
}

void FtRenderer::Begin(int width, int height, uint32_t clearColor)
{
	m_w = width; m_h = height;
	m_verts.clear();
	if (!m_ok) return;
	g.Viewport(0, 0, width, height);
	g.ClearColor(((clearColor >> 24) & 255) / 255.0f, ((clearColor >> 16) & 255) / 255.0f,
	             ((clearColor >> 8) & 255) / 255.0f, 1.0f);
	g.Clear(GL_COLOR_BUFFER_BIT);
}

void FtRenderer::Quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t c)
{
	const uint8_t r = static_cast<uint8_t>(c >> 24), gg = static_cast<uint8_t>(c >> 16),
	              b = static_cast<uint8_t>(c >> 8), a = static_cast<uint8_t>(c);
	const Vertex v[6] = {
		{x0, y0, u0, v0, r, gg, b, a}, {x1, y0, u1, v0, r, gg, b, a}, {x1, y1, u1, v1, r, gg, b, a},
		{x0, y0, u0, v0, r, gg, b, a}, {x1, y1, u1, v1, r, gg, b, a}, {x0, y1, u0, v1, r, gg, b, a},
	};
	m_verts.insert(m_verts.end(), v, v + 6);
}

void FtRenderer::Text(int x, int y, int scale, const std::string& s, uint32_t color)
{
	if (!m_ok) return;
	int cx = x;
	for (const char ch : s) {
		const unsigned char uc = static_cast<unsigned char>(ch);
		const int gi = (uc >= 32 && uc <= 126) ? uc - 32 : '?' - 32;
		if (gi != 0) {
			const float u0 = static_cast<float>(gi * 8) / kAtlasW, u1 = static_cast<float>(gi * 8 + 8) / kAtlasW;
			Quad(static_cast<float>(cx), static_cast<float>(y), static_cast<float>(cx + 8 * scale), static_cast<float>(y + 8 * scale),
			     u0, 0.0f, u1, 1.0f, color);
		}
		cx += 8 * scale;
	}
}

void FtRenderer::Rect(int x, int y, int w, int h, uint32_t color)
{
	if (!m_ok) return;
	const float u = static_cast<float>((kGlyphs - 1) * 8 + 4) / kAtlasW;
	Quad(static_cast<float>(x), static_cast<float>(y), static_cast<float>(x + w), static_cast<float>(y + h), u, 0.5f, u, 0.5f, color);
}

void FtRenderer::End()
{
	if (!m_ok || m_verts.empty()) return;
	g.UseProgram(m_prog);
	g.Uniform2f(m_uViewport, static_cast<float>(m_w), static_cast<float>(m_h));
	g.Disable(GL_DEPTH_TEST);
	g.Disable(GL_CULL_FACE);
	g.Enable(GL_BLEND);
	g.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	g.ActiveTexture(GL_TEXTURE0);
	g.BindTexture(GL_TEXTURE_2D, m_tex);
	g.BindVertexArray(m_vao);
	g.BindBuffer(GL_ARRAY_BUFFER, m_vbo);
	g.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m_verts.size() * sizeof(Vertex)), m_verts.data(), GL_STREAM_DRAW);
	g.DrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_verts.size()));
}

bool FtRenderer::ReadPixels(int w, int h, std::vector<uint8_t>& rgb)
{
	if (!m_ok || w <= 0 || h <= 0) return false;
	g.PixelStorei(GL_PACK_ALIGNMENT, 1);
	rgb.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 3, 0);
	g.ReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
	return true;
}
