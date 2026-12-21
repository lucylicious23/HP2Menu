// HP2Menu - minimal 2D renderer on top of the game's Direct3D 8 device.
// One texture atlas (GDI-baked fonts + a white block for solid shapes), one batched draw call per frame.
#pragma once
#include "util.h"
#include "d3d8min.h"
#include <vector>

enum FontId { FONT_TITLE, FONT_ITEM, FONT_SMALL, FONT_COUNT };
enum Align { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };

class Renderer {
public:
    bool BeginFrame(IDirect3DDevice8* dev);  // BeginScene + state setup; false -> draw nothing
    void EndFrame();                         // flush, restore state, EndScene
    void OnLostDevice();   // before IDirect3DDevice8::Reset
    void Shutdown();

    void Rect(float x, float y, float w, float h, DWORD color);
    void RectGrad(float x, float y, float w, float h, DWORD tl, DWORD tr, DWORD bl, DWORD br);
    void Tri(float x0, float y0, float x1, float y1, float x2, float y2, DWORD color);
    // size = extra scale for this call (1 = baked size); returns the advance width
    float Text(float x, float y, FontId f, const char* utf8, DWORD color, Align a = ALIGN_LEFT, float size = 1.0f);
    float TextWidth(FontId f, const char* utf8, float size = 1.0f);
    float LineHeight(FontId f, float size = 1.0f) const { return fonts_[f].lineHeight * size; }
    void SetUserScale(float s) { userScale_ = s; }

    float Width() const { return (float)w_; }
    float Height() const { return (float)h_; }
    float Scale() const { return scale_; }

private:
    struct Vtx { float x, y, z, rhw; DWORD c; float u, v; };
    struct Glyph { float u0, v0, u1, v1; float w, h; float ox; float adv; };
    struct Font { Glyph g[256]; float lineHeight = 0; };

    bool BuildAtlas();
    void Quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1, DWORD c);
    void Flush();

    IDirect3DDevice8* dev_ = nullptr;
    IDirect3DTexture8* tex_ = nullptr;
    IDirect3DSurface8* oldRT_ = nullptr;
    IDirect3DSurface8* oldDS_ = nullptr;
    DWORD stateBlock_ = 0;
    int w_ = 0, h_ = 0, atlasForH_ = 0;
    float scale_ = 1.0f, userScale_ = 1.0f, atlasScale_ = 0.0f;
    float whiteU_ = 0, whiteV_ = 0;
    Font fonts_[FONT_COUNT];
    std::vector<Vtx> verts_;
};

// colour helpers (ARGB)
inline DWORD RGBA(int r, int g, int b, int a = 255) { return ((DWORD)a << 24) | ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)b; }
inline DWORD Fade(DWORD c, float alpha) {
    DWORD a = (DWORD)((c >> 24) * (alpha < 0 ? 0 : alpha > 1 ? 1 : alpha));
    return (c & 0x00FFFFFF) | (a << 24);
}
