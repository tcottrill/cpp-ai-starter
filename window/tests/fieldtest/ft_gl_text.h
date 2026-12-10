#pragma once
// ft_gl_text.h - the field test's whole renderer: a solid background, text from
// an embedded 8x8 bitmap font (ASCII 32..126, upper and lower case) and
// rectangles. One shader, one streaming vertex buffer, GL 3.3 core. Every GL
// function comes through LinuxGl_GetProcAddress; the types are declared here.
#include <cstdint>
#include <string>
#include <vector>

class FtRenderer {
public:
	// A GL context must be current. False (and a logged reason) when the
	// shader or the buffers cannot be made; the program then runs without
	// drawing.
	bool Init();
	bool Ok() const { return m_ok; }

	// Strings from glGetString, for the environment step.
	std::string vendor, renderer, version, glsl;

	// Colors are 0xRRGGBBAA.
	void Begin(int width, int height, uint32_t clearColor);
	void Text(int x, int y, int scale, const std::string& s, uint32_t color);
	void Rect(int x, int y, int w, int h, uint32_t color);
	void End();
	// Reads the back buffer (call after End, before SwapBuffers). 24-bit RGB, rows bottom-up as glReadPixels returns them.
	bool ReadPixels(int w, int h, std::vector<uint8_t>& rgb);

	static int GlyphW(int scale) { return 8 * scale; }
	static int LineH(int scale) { return 9 * scale; }

private:
	struct Vertex { float x, y, u, v; uint8_t r, g, b, a; };
	void Quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t color);

	bool m_ok = false;
	unsigned m_prog = 0, m_vao = 0, m_vbo = 0, m_tex = 0;
	int m_uViewport = -1;
	int m_w = 0, m_h = 0;
	std::vector<Vertex> m_verts;
};
