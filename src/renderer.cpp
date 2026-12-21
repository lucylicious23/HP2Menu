#include "renderer.h"
#include <cmath>
#include <cstring>

static const DWORD kFVF = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

// Decode the next UTF-8 code point; anything outside Latin-1 becomes '?'.
// The atlas holds Latin-1 (0..255). Code points outside it get the closest Latin-1 look-alike.
static unsigned ToLatin1(unsigned cp) {
    if (cp <= 0xFF) return (cp >= 0x80 && cp < 0xA0) ? '?' : cp;
    switch (cp) {
    case 0x2018: case 0x2019: case 0x201A: case 0x2032: return '\'';
    case 0x201C: case 0x201D: case 0x201E: case 0x2033: return '"';
    case 0x2013: case 0x2014: case 0x2212: case 0x2010: case 0x2011: return '-';
    case 0x2026: return '.';                      // …
    case 0x2192: case 0x21D2: case 0x25B6: return 0xBB;  // → as »
    case 0x2190: case 0x21D0: case 0x25C0: return 0xAB;  // ← as «
    case 0x2022: case 0x25CF: return 0xB7;        // •
    case 0x2248: return '~';
    case 0x2264: return '<';
    case 0x2265: return '>';
    case 0x20AC: return 'E';
    case 0x2122: return 'T';
    case 0x0152: return 'O';
    case 0x0153: return 'o';
    case 0x0160: return 'S';
    case 0x0161: return 's';
    case 0x0178: return 'Y';
    case 0x017D: return 'Z';
    case 0x017E: return 'z';
    default: return '?';
    }
}

// Windows-1252 bytes 0x80..0x9F (game data such as cars.ini or music.ini is cp1252, not UTF-8)
static unsigned Cp1252(unsigned char c) {
    static const unsigned short k[32] = {0x20AC, '?', 0x201A, 'f', 0x201E, 0x2026, '+', '+', '^', '%', 0x0160, '<', 0x0152, '?', 0x017D, '?',
                                         '?', 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, '~', 0x2122, 0x0161, '>', 0x0153, '?', 0x017E, 0x0178};
    return c >= 0x80 && c < 0xA0 ? k[c - 0x80] : c;
}

// UTF-8 decoder that falls back to Windows-1252 for bytes that do not form a valid UTF-8 sequence,
// so "Murciélago" from the game's own data shows the same as the menu's own UTF-8 text.
static unsigned NextChar(const char*& s) {
    unsigned char c = (unsigned char)*s++;
    if (c < 0x80) return c;
    int extra = (c >= 0xF0 && c < 0xF8) ? 3 : (c >= 0xE0) ? 2 : (c >= 0xC2) ? 1 : 0;
    if (extra && c < 0xF8) {
        unsigned cp = c & (0x3F >> extra);
        bool ok = true;
        for (int i = 0; i < extra; ++i) {
            unsigned char d = (unsigned char)s[i];
            if ((d & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (d & 0x3F);
        }
        if (ok) {
            s += extra;
            return ToLatin1(cp);
        }
    }
    return ToLatin1(Cp1252(c));  // a lone byte: Windows-1252
}

bool Renderer::BeginFrame(IDirect3DDevice8* dev) {
    if (dev != dev_) {  // new device: drop everything bound to the old one
        Shutdown();
        dev_ = dev;
    }
    IDirect3DSurface8* bb = nullptr;
    if (FAILED(dev_->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return false;
    D3DSURFACE_DESC d;
    bb->GetDesc(&d);
    w_ = (int)d.Width;
    h_ = (int)d.Height;
    if (w_ < 64 || h_ < 64) { bb->Release(); return false; }
    scale_ = h_ / 1080.0f;
    if (scale_ < 0.45f) scale_ = 0.45f;
    scale_ *= userScale_;

    if (!tex_ || std::abs(scale_ - atlasScale_) > 0.02f) {
        if (tex_) { tex_->Release(); tex_ = nullptr; }
        if (!BuildAtlas()) { bb->Release(); return false; }
        atlasForH_ = h_;
        atlasScale_ = scale_;
    }
    if (FAILED(dev_->BeginScene())) { bb->Release(); return false; }
    if (!stateBlock_ && FAILED(dev_->CreateStateBlock(D3DSBT_ALL, &stateBlock_))) stateBlock_ = 0;
    if (stateBlock_) dev_->CaptureStateBlock(stateBlock_);

    // draw onto the back buffer even if the game left another target bound
    oldRT_ = oldDS_ = nullptr;
    dev_->GetRenderTarget(&oldRT_);
    dev_->GetDepthStencilSurface(&oldDS_);
    if (oldRT_ != bb) dev_->SetRenderTarget(bb, nullptr);
    bb->Release();

    D3DVIEWPORT8 vp = {0, 0, (DWORD)w_, (DWORD)h_, 0.0f, 1.0f};
    dev_->SetViewport(&vp);
    dev_->SetVertexShader(kFVF);
    dev_->SetPixelShader(0);
    dev_->SetTexture(0, tex_);
    dev_->SetTexture(1, nullptr);
    dev_->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev_->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev_->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev_->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    dev_->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev_->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev_->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev_->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
    dev_->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    dev_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev_->SetRenderState(D3DRS_CLIPPING, TRUE);
    dev_->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev_->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
    dev_->SetRenderState(D3DRS_WRAP0, 0);
    dev_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    dev_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    dev_->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    dev_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    dev_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    dev_->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    dev_->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    dev_->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    dev_->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
    dev_->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
    dev_->SetTextureStageState(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
    dev_->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    dev_->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
    dev_->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    dev_->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    verts_.clear();
    return true;
}

void Renderer::EndFrame() {
    Flush();
    if (oldRT_) {
        dev_->SetRenderTarget(oldRT_, oldDS_);
        oldRT_->Release();
        oldRT_ = nullptr;
    }
    if (oldDS_) { oldDS_->Release(); oldDS_ = nullptr; }
    if (stateBlock_) dev_->ApplyStateBlock(stateBlock_);
    dev_->EndScene();
}

void Renderer::OnLostDevice() {
    // The atlas lives in the managed pool and survives Reset; state blocks are recreated to be safe.
    if (dev_ && stateBlock_) dev_->DeleteStateBlock(stateBlock_);
    stateBlock_ = 0;
}

void Renderer::Shutdown() {
    OnLostDevice();
    if (tex_) { tex_->Release(); tex_ = nullptr; }
    atlasForH_ = 0;
    atlasScale_ = 0.0f;
    dev_ = nullptr;
}

void Renderer::Flush() {
    if (verts_.empty()) return;
    const UINT maxTris = 20000;
    UINT total = (UINT)verts_.size() / 3;
    for (UINT first = 0; first < total; first += maxTris) {
        UINT n = (total - first < maxTris) ? total - first : maxTris;
        dev_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, n, &verts_[first * 3], sizeof(Vtx));
    }
    verts_.clear();
}

void Renderer::Quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1, DWORD c) {
    x -= 0.5f;  // texel/pixel alignment for D3D8/9
    y -= 0.5f;
    Vtx a = {x, y, 0, 1, c, u0, v0}, b = {x + w, y, 0, 1, c, u1, v0};
    Vtx d = {x, y + h, 0, 1, c, u0, v1}, e = {x + w, y + h, 0, 1, c, u1, v1};
    verts_.push_back(a); verts_.push_back(b); verts_.push_back(d);
    verts_.push_back(b); verts_.push_back(e); verts_.push_back(d);
}

void Renderer::Rect(float x, float y, float w, float h, DWORD color) {
    Quad(x, y, w, h, whiteU_, whiteV_, whiteU_, whiteV_, color);
}

void Renderer::RectGrad(float x, float y, float w, float h, DWORD tl, DWORD tr, DWORD bl, DWORD br) {
    x -= 0.5f;
    y -= 0.5f;
    Vtx a = {x, y, 0, 1, tl, whiteU_, whiteV_}, b = {x + w, y, 0, 1, tr, whiteU_, whiteV_};
    Vtx d = {x, y + h, 0, 1, bl, whiteU_, whiteV_}, e = {x + w, y + h, 0, 1, br, whiteU_, whiteV_};
    verts_.push_back(a); verts_.push_back(b); verts_.push_back(d);
    verts_.push_back(b); verts_.push_back(e); verts_.push_back(d);
}

void Renderer::Tri(float x0, float y0, float x1, float y1, float x2, float y2, DWORD c) {
    Vtx a = {x0, y0, 0, 1, c, whiteU_, whiteV_}, b = {x1, y1, 0, 1, c, whiteU_, whiteV_}, d = {x2, y2, 0, 1, c, whiteU_, whiteV_};
    verts_.push_back(a); verts_.push_back(b); verts_.push_back(d);
}

float Renderer::TextWidth(FontId f, const char* s, float size) {
    float w = 0;
    while (*s) w += fonts_[f].g[NextChar(s)].adv;
    return w * size;
}

float Renderer::Text(float x, float y, FontId f, const char* s, DWORD color, Align a, float size) {
    if (a != ALIGN_LEFT) {
        float w = TextWidth(f, s, size);
        x -= (a == ALIGN_CENTER) ? w * 0.5f : w;
    }
    if (size == 1.0f) {
        x = std::floor(x + 0.5f);
        y = std::floor(y + 0.5f);
    }
    const Font& font = fonts_[f];
    float start = x;
    while (*s) {
        const Glyph& g = font.g[NextChar(s)];
        if (g.w > 0) Quad(x - g.ox * size, y, g.w * size, g.h * size, g.u0, g.v0, g.u1, g.v1, color);
        x += g.adv * size;
    }
    return x - start;
}

// Bake Latin-1 glyphs of three fonts into one A8R8G8B8 texture with GDI.
bool Renderer::BuildAtlas() {
    struct Spec { const wchar_t* face; int px; int weight; BOOL italic; } specs[FONT_COUNT] = {
        {L"Segoe UI Black", (int)(58 * scale_), FW_BLACK, TRUE},
        {L"Segoe UI Semibold", (int)(22 * scale_), FW_SEMIBOLD, FALSE},
        {L"Segoe UI", (int)(18 * scale_), FW_NORMAL, FALSE},
    };
    const int texW = (scale_ > 1.25f) ? 2048 : 1024;
    int texH = texW;

    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = texW;
    bi.bmiHeader.biHeight = -texH;  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dc || !bmp || !bits) {
        util::Log("atlas: GDI allocation failed");
        if (bmp) DeleteObject(bmp);
        if (dc) DeleteDC(dc);
        return false;
    }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    memset(bits, 0, (size_t)texW * texH * 4);
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);
    SetTextAlign(dc, TA_TOP | TA_LEFT);

    int penX = 8, penY = 0, rowH = 0;  // 4x4 white block reserved at (0,0)
    for (int f = 0; f < FONT_COUNT; ++f) {
        HFONT font = CreateFontW(-specs[f].px, 0, 0, 0, specs[f].weight, specs[f].italic, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, specs[f].face);
        HGDIOBJ oldFont = SelectObject(dc, font);
        TEXTMETRICW tm;
        GetTextMetricsW(dc, &tm);
        fonts_[f].lineHeight = (float)tm.tmHeight;
        for (int ch = 0; ch < 256; ++ch) {
            Glyph& g = fonts_[f].g[ch];
            memset(&g, 0, sizeof(g));
            if (ch < 32 || (ch >= 127 && ch < 160)) continue;
            ABC abc;
            if (!GetCharABCWidthsW(dc, (UINT)ch, (UINT)ch, &abc)) {
                SIZE sz;
                GetTextExtentPoint32W(dc, (const wchar_t*)&ch, 1, &sz);
                abc.abcA = 0; abc.abcB = sz.cx; abc.abcC = 0;
            }
            // The ink (black box B) starts abcA pixels right of the pen position. Bake it so the ink
            // starts at penX + pad and remember the offset, otherwise glyphs with a left bearing
            // (I, 1, 2 ...) get cut off and bleed into their neighbour.
            const int pad = 2;
            int cellW = (int)abc.abcB + 2 * pad;
            int cellH = tm.tmHeight;
            if (penX + cellW >= texW) { penX = 0; penY += rowH + pad; rowH = 0; }
            if (penY + cellH >= texH) { util::Log("atlas: texture full at font %d char %d", f, ch); break; }
            wchar_t wc = (wchar_t)ch;
            TextOutW(dc, penX + pad - abc.abcA, penY, &wc, 1);
            g.ox = (float)(pad - abc.abcA);
            g.w = (float)cellW;
            g.h = (float)cellH;
            g.adv = (float)(abc.abcA + (int)abc.abcB + abc.abcC);
            g.u0 = (float)penX / texW;
            g.v0 = (float)penY / texH;
            g.u1 = (float)(penX + cellW) / texW;
            g.v1 = (float)(penY + cellH) / texH;
            penX += cellW + pad;
            if (cellH > rowH) rowH = cellH;
        }
        SelectObject(dc, oldFont);
        DeleteObject(font);
        penX = 0; penY += rowH + 2; rowH = 0;
    }
    GdiFlush();

    bool ok = false;
    if (SUCCEEDED(dev_->CreateTexture(texW, texH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex_)) && tex_) {
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(tex_->LockRect(0, &lr, nullptr, 0))) {
            const DWORD* src = (const DWORD*)bits;
            for (int y = 0; y < texH; ++y) {
                DWORD* dst = (DWORD*)((BYTE*)lr.pBits + y * lr.Pitch);
                for (int x = 0; x < texW; ++x) {
                    DWORD p = src[y * texW + x];
                    DWORD r = (p >> 16) & 0xFF, gg = (p >> 8) & 0xFF, b = p & 0xFF;
                    DWORD a = r > gg ? (r > b ? r : b) : (gg > b ? gg : b);
                    if (x < 4 && y < 4) a = 255;  // white block for solid shapes
                    dst[x] = (a << 24) | 0x00FFFFFF;
                }
            }
            tex_->UnlockRect(0);
            ok = true;
        }
    }
    whiteU_ = 2.0f / texW;
    whiteV_ = 2.0f / texH;
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    util::Log("atlas: %dx%d for %dx%d (scale %.2f) %s", texW, texH, w_, h_, scale_, ok ? "ok" : "FAILED");
    if (!ok && tex_) { tex_->Release(); tex_ = nullptr; }
    return ok;
}
