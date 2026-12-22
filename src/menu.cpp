#include "menu.h"
#include "version.h"
#include <cmath>
#include <cstdio>
#include <cstdarg>
#include <algorithm>

static const float kWidth = 460.0f, kPad = 16.0f;  // 1080p units
static const float kMinTextSize = 0.84f;           // below this a row is cut instead of shrunk further

const Theme kThemes[] = {
    {RGBA(30, 110, 235), RGBA(8, 28, 80), "Polizei-Blau"},
    {RGBA(215, 30, 40), RGBA(70, 6, 10), "Sirenen-Rot"},
    {RGBA(240, 130, 20), RGBA(90, 35, 0), "Hot-Pursuit-Orange"},
    {RGBA(30, 190, 100), RGBA(5, 55, 30), "Gift-Grün"},
    {RGBA(150, 70, 230), RGBA(40, 10, 75), "Neon-Lila"},
    {RGBA(225, 225, 225), RGBA(45, 45, 50), "Weiß"},
};
const int kThemeCount = sizeof(kThemes) / sizeof(kThemes[0]);

static std::string Fmt(const char* fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return buf;
}

// ------------------------------------------------------------------------------------------
// items
// ------------------------------------------------------------------------------------------
Menu::Item& Menu::Add(Kind k, const char* label, const char* desc) {
    items_.push_back(Item());
    Item& it = items_.back();
    it.kind = k;
    it.label = label ? label : "";
    if (desc) it.desc = desc;
    return it;
}

// "LICHT & SONNE" -> "Licht & Sonne" for section entries; acronyms stay, labels with lower case stay as they are
static bool WordChar(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '\'' || c >= 0x80;
}
static std::string PrettyWord(const std::string& w) {
    static const char* const kKeep[] = {"KI", "AI", "NFS", "HUD", "LOD", "FOV", "PS2", "ID", "TV"};
    for (const char* k : kKeep)
        if (w == k) return w;
    bool dotted = w.find('.') != std::string::npos;
    std::string o = w;
    for (size_t i = dotted ? 0 : 1; i < o.size(); ++i) {
        unsigned char c = (unsigned char)o[i];
        if (c >= 'A' && c <= 'Z') o[i] = (char)(c + 32);
        else if (c >= 0x80 && c <= 0x9E && c != 0x97 && i > 0 && (unsigned char)o[i - 1] == 0xC3 && (dotted || i > 1)) o[i] = (char)(c + 32);  // UTF-8 Ä Ö Ü
    }
    return o;
}
static std::string PrettySection(const std::string& s) {
    for (unsigned char c : s)
        if (c >= 'a' && c <= 'z') return s;
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (!WordChar((unsigned char)s[i])) { out += s[i++]; continue; }
        size_t j = i;
        while (j < s.size() && WordChar((unsigned char)s[j])) ++j;
        out += PrettyWord(s.substr(i, j - i));
        i = j;
    }
    return out;
}

// the other way round for titles: "Freecam anpassen" -> "FREECAM ANPASSEN"
static std::string UpperCase(std::string s) {
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 'a' && c <= 'z') s[i] = (char)(c - 32);
        else if (i > 0 && (unsigned char)s[i - 1] == 0xC3 && c >= 0xA0 && c <= 0xBE && c != 0xB7) s[i] = (char)(c - 32);  // UTF-8 ä ö ü é ...
    }
    return s;
}

bool Menu::Hidden(const char* label) {
    if (!secHide_) return false;
    if (secEntry_ >= 0 && secEntry_ < (int)items_.size()) {
        Item& e = items_[secEntry_];
        if (e.autoDesc && label && *label) {
            if (e.secCount < 6) e.desc += (e.desc.empty() ? "" : "  ·  ") + std::string(label);
            else if (e.secCount == 6) e.desc += "  ...";
        }
        ++e.secCount;
    }
    return true;
}

void Menu::Title(const char* t) { title_ = t; }

bool Menu::Action(const char* label, const char* desc, const char* right) {
    if (Hidden(label)) return false;
    Item& it = Add(K_ACTION, label, desc);
    if (right) it.value = right;
    return Selected() && in_ && in_->accept;
}

bool Menu::Toggle(const char* label, bool& v, const char* desc) {
    if (Hidden(label)) return false;
    Item& it = Add(K_TOGGLE, label, desc);
    bool changed = false;
    if (Selected() && in_ && in_->accept) {
        v = !v;
        changed = true;
    }
    it.on = v;
    return changed;
}

bool Menu::Float(const char* label, float& v, float mn, float mx, float step, const char* fmt, const char* desc) {
    if (Hidden(label)) return false;
    Item& it = Add(K_VALUE, label, desc);
    bool changed = false;
    if (Selected() && in_) {
        float st = in_->fast ? step * 10.0f : step;
        float nv = v;
        if (in_->left) nv -= st;
        if (in_->right) nv += st;
        if (nv < mn) nv = mn;
        if (nv > mx) nv = mx;
        nv = std::round(nv / step) * step;  // avoid float drift
        if (nv != v) { v = nv; changed = true; }
    }
    it.value = Fmt(fmt, v);
    return changed;
}

bool Menu::Int(const char* label, int& v, int mn, int mx, int step, const char* fmt, const char* desc) {
    if (Hidden(label)) return false;
    Item& it = Add(K_VALUE, label, desc);
    bool changed = false;
    if (Selected() && in_) {
        int st = in_->fast ? step * 10 : step;
        int nv = v;
        if (in_->left) nv -= st;
        if (in_->right) nv += st;
        if (nv < mn) nv = mn;
        if (nv > mx) nv = mx;
        if (nv != v) { v = nv; changed = true; }
    }
    it.value = Fmt(fmt ? fmt : "%d", v);
    return changed;
}

bool Menu::List(const char* label, int& idx, const char* const* names, int count, const char* desc) {
    if (Hidden(label)) return false;
    Item& it = Add(K_VALUE, label, desc);
    bool changed = false;
    if (count > 0 && Selected() && in_) {
        int nv = idx;
        if (in_->left) nv = (nv + count - 1) % count;
        if (in_->right || in_->accept) nv = (nv + 1) % count;
        if (nv != idx) { idx = nv; changed = true; }
    }
    if (idx < 0 || idx >= count) idx = 0;
    it.value = count > 0 ? names[idx] : "";
    return changed;
}

bool Menu::Sub(const char* label, PageFn page, const char* desc, const char* right) {
    if (Hidden(label)) return false;
    Item& it = Add(K_SUB, label, desc);
    if (right) it.value = right;
    if (Selected() && in_ && in_->accept) {
        pendingPush_ = page;
        return true;
    }
    return false;
}

void Menu::Info(const char* label, const char* value, const char* desc) {
    if (Hidden(label)) return;
    Item& it = Add(K_INFO, label, desc);
    if (value) it.value = value;
}

void Menu::Section(const char* label, const char* desc) {
    std::string l = label ? label : "";
    if (!foldSections) {
        Add(K_SECTION, UpperCase(l).c_str(), nullptr);
        return;
    }
    int occ = 0;  // the same header twice on one page stays two sections
    bool seen = false;
    for (auto& p : secSeen_)
        if (p.first == l) occ = ++p.second, seen = true;
    if (!seen) secSeen_.push_back({l, 0});
    const Level& lv = stack_.back();
    if (lv.sec.empty()) {  // overview: the section becomes an entry, its items are hidden
        secHide_ = false;
        Item& it = Add(K_SUB, PrettySection(l).c_str(), desc);
        it.autoDesc = desc == nullptr;
        secEntry_ = (int)items_.size() - 1;
        if (Selected() && in_ && in_->accept) pendingSec_ = l, pendingSecOcc_ = occ, pendingSecSet_ = true;
        secHide_ = true;
    } else {  // inside a section: only its own items
        secHide_ = !(l == lv.sec && occ == lv.secOcc);
        if (!secHide_) secFound_ = true;
    }
}

void Menu::EndSection() {
    if (!foldSections || stack_.empty()) return;
    secEntry_ = -1;
    secHide_ = !stack_.back().sec.empty();
}

// ------------------------------------------------------------------------------------------
// state
// ------------------------------------------------------------------------------------------
void Menu::Open(PageFn root) {
    if (open_) return;
    open_ = true;
    if (stack_.empty() || stack_.front().page != root) {
        stack_.clear();
        stack_.push_back({root, 0, 0, std::string(), 0});
    }
    hlY_ = -1.0f;
}

void Menu::Close() { open_ = false; }

void Menu::Notify(const char* fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    toasts_.push_back({buf, -1.0, 3.8});
    if (toasts_.size() > 5) toasts_.erase(toasts_.begin());
}

void Menu::NotifyLong(double seconds, const char* text) {
    toasts_.push_back({text ? text : "", -1.0, seconds < 1.0 ? 1.0 : seconds});
    if (toasts_.size() > 5) toasts_.erase(toasts_.begin());
}

void Menu::Navigate(int dir) {
    Level& lv = stack_.back();
    int n = (int)items_.size();
    if (n == 0) return;
    int s = lv.sel;
    for (int tries = 0; tries < n; ++tries) {
        s = (s + dir + n) % n;
        if (Selectable(s)) break;
    }
    lv.sel = s;
}

void Menu::Frame(Renderer& r, const MenuInput& in, double now, float dt) {
    float target = open_ ? 1.0f : 0.0f;
    alpha_ += (target - alpha_) * (dt * 14.0f > 1.0f ? 1.0f : dt * 14.0f);
    if (std::fabs(alpha_ - target) < 0.01f) alpha_ = target;
    if (alpha_ <= 0.0f || stack_.empty()) return;

    // build pass: the page emits its items; the selected item consumes accept/left/right
    Level& lv = stack_.back();
    items_.clear();
    title_.clear();
    parentTitle_.clear();
    pendingPush_ = nullptr;
    bool inSection = foldSections && !lv.sec.empty();
    secEntry_ = -1, secHide_ = inSection, secFound_ = false, pendingSecSet_ = false;
    secSeen_.clear();
    in_ = open_ ? &in : nullptr;
    lv.page(*this);
    in_ = nullptr;
    secHide_ = false;
    if (inSection) {
        if (!secFound_ && stack_.size() > 1) {  // the section is gone (race ended, feature unavailable): back to the page
            stack_.pop_back();
            hlY_ = -1.0f;
            return;
        }
        parentTitle_ = title_;
        title_ = UpperCase(lv.sec);
    }

    int n = (int)items_.size();
    if (n > 0) {
        if (lv.sel >= n) lv.sel = n - 1;
        if (lv.sel < 0) lv.sel = 0;
        if (!Selectable(lv.sel)) Navigate(+1);
    }

    if (open_) {
        if (pendingPush_) {
            stack_.push_back({pendingPush_, 0, 0, std::string(), 0});
            hlY_ = -1.0f;
        } else if (pendingSecSet_) {
            PageFn p = lv.page;
            stack_.push_back({p, 0, 0, pendingSec_, pendingSecOcc_});
            hlY_ = -1.0f;
        } else if (in.back) {
            stack_.pop_back();
            hlY_ = -1.0f;
            if (stack_.empty()) {
                Close();
                return;
            }
        } else if (n > 0) {
            if (in.up) Navigate(-1);
            if (in.down) Navigate(+1);
        }
    }
    Draw(r, now, dt);
}

// ------------------------------------------------------------------------------------------
// drawing
// ------------------------------------------------------------------------------------------
// one character back from position n without splitting a UTF-8 sequence
static size_t Utf8Back(const std::string& t, size_t n) {
    if (n == 0) return 0;
    --n;
    while (n > 0 && ((unsigned char)t[n] & 0xC0) == 0x80) --n;
    return n;
}

static std::string CutTo(Renderer& r, FontId f, const std::string& t, float width, float size) {
    if (r.TextWidth(f, t.c_str(), size) <= width) return t;
    size_t n = t.size();
    while (n > 0 && r.TextWidth(f, (t.substr(0, n) + "...").c_str(), size) > width) n = Utf8Back(t, n);
    while (n > 0 && t[n - 1] == ' ') --n;
    return t.substr(0, n) + "...";
}

float Menu::RowSideWidth(const Item& it, bool sel, float s) const {
    switch (it.kind) {
    case K_TOGGLE: return 18.0f * s;
    case K_SUB: return 8.0f * s + (it.value.empty() ? 0.0f : 10.0f * s);
    case K_VALUE: return sel ? 26.0f * s : 0.0f;  // < and > with their spacing
    default: return 0.0f;
    }
}

Menu::RowText Menu::FitRow(Renderer& r, const Item& it, bool sel) const {
    const float s = r.Scale(), avail = kWidth * s - 2 * kPad * s - RowSideWidth(it, sel, s);
    const float gap = it.value.empty() && it.kind != K_TOGGLE && it.kind != K_SUB ? 0.0f : 14.0f * s;
    const float lw = r.TextWidth(FONT_ITEM, it.label.c_str()), vw = r.TextWidth(FONT_ITEM, it.value.c_str());
    RowText t = {it.label, it.value, 1.0f, false};
    const float need = lw + vw, room = avail - gap;
    if (need <= room) return t;
    t.size = room / need;
    if (t.size >= kMinTextSize) return t;
    t.size = kMinTextSize;
    t.cut = true;
    // the value keeps at least 45 % of the row, the label gets what is left
    float lwS = lw * t.size, vwS = vw * t.size;
    float forValue = (std::min)(vwS, (std::max)(room - lwS, room * 0.45f));
    t.value = it.value.empty() ? it.value : CutTo(r, FONT_ITEM, it.value, forValue, t.size);
    t.label = CutTo(r, FONT_ITEM, it.label, room - r.TextWidth(FONT_ITEM, t.value.c_str(), t.size), t.size);
    return t;
}

std::vector<std::string> Menu::Problems(Renderer& r) const {
    std::vector<std::string> out;
    for (const Item& it : items_) {
        if (it.kind == K_SECTION) continue;
        RowText t = FitRow(r, it, it.kind == K_VALUE);
        if (t.cut) out.push_back("row cut: " + it.label + "  |  " + it.value);
        else if (t.size < 0.92f) out.push_back(Fmt("row at %.0f %%: ", t.size * 100) + it.label + "  |  " + it.value);
        if (it.desc.size() > 420) out.push_back(Fmt("description has %d characters: ", (int)it.desc.size()) + it.label);
    }
    return out;
}

std::vector<std::string> Menu::Wrap(Renderer& r, FontId f, const std::string& text, float width) {
    std::vector<std::string> lines;
    std::string line, word;
    auto flushWord = [&]() {
        if (word.empty()) return;
        while (r.TextWidth(f, word.c_str()) > width) {  // a path or a long German compound: break inside the word
            size_t n = word.size();
            while (n > 1 && r.TextWidth(f, word.substr(0, n).c_str()) > width) n = Utf8Back(word, n);
            if (n <= 1) break;
            if (!line.empty()) lines.push_back(line), line.clear();
            lines.push_back(word.substr(0, n));
            word.erase(0, n);
        }
        std::string cand = line.empty() ? word : line + " " + word;
        if (!line.empty() && r.TextWidth(f, cand.c_str()) > width) {
            lines.push_back(line);
            line = word;
        } else {
            line = cand;
        }
        word.clear();
    };
    for (char c : text) {
        if (c == ' ') flushWord();
        else if (c == '\n') { flushWord(); lines.push_back(line); line.clear(); }
        else word += c;
    }
    flushWord();
    if (!line.empty()) lines.push_back(line);
    return lines;
}

void Menu::Draw(Renderer& r, double now, float dt) {
    if (stack_.empty()) return;
    const float s = r.Scale();
    const Theme& th = kThemes[(theme >= 0 && theme < kThemeCount) ? theme : 0];
    const float a = alpha_;
    auto C = [a](DWORD c) { return Fade(c, ((c >> 24) / 255.0f) * a); };

    const float W = kWidth * s;
    const float x = rightSide ? r.Width() - posX * s - W : posX * s;
    float y = posY * s;
    const float pad = kPad * s;

    // --- header banner ---
    const float headerH = 108.0f * s;
    r.RectGrad(x, y, W, headerH, C(th.accent), C(th.accentDark), C(Fade(th.accent, 0.85f)), C(RGBA(0, 0, 0, 235)));
    // speed stripes
    for (int i = 0; i < 3; ++i) {
        float sx = x + W * (0.52f + 0.13f * i), sw = W * 0.06f;
        DWORD c = C(RGBA(255, 255, 255, 18 + i * 8));
        r.Tri(sx, y, sx + sw, y, sx - headerH * 0.45f, y + headerH, c);
        r.Tri(sx + sw, y, sx + sw - headerH * 0.45f, y + headerH, sx - headerH * 0.45f, y + headerH, c);
    }
    const char* head = "HOT PURSUIT 2";
    float tw = r.TextWidth(FONT_TITLE, head);
    float fit = (W - 2 * pad) / tw;
    float tsize = fit < 1.0f ? fit : 1.0f;
    float ty = y + headerH * 0.5f - r.LineHeight(FONT_TITLE, tsize) * 0.58f;
    r.Text(x + W * 0.5f + 3 * s, ty + 3 * s, FONT_TITLE, head, C(RGBA(0, 0, 0, 120)), ALIGN_CENTER, tsize);
    r.Text(x + W * 0.5f, ty, FONT_TITLE, head, C(RGBA(255, 255, 255)), ALIGN_CENTER, tsize);
    r.Text(x + W * 0.5f, ty + r.LineHeight(FONT_TITLE, tsize) * 0.86f, FONT_SMALL, "M O D   M E N U", C(RGBA(255, 255, 255, 200)),
           ALIGN_CENTER);
    // police light bar
    bool phase = fmod(now, 0.5) < 0.25;
    float lb = 5.0f * s;
    r.Rect(x, y + headerH - lb, W * 0.5f, lb, C(phase ? RGBA(255, 40, 40) : RGBA(90, 10, 10)));
    r.Rect(x + W * 0.5f, y + headerH - lb, W * 0.5f, lb, C(phase ? RGBA(15, 25, 90) : RGBA(40, 110, 255)));
    y += headerH;

    // --- subtitle ---
    Level& lv = stack_.back();
    int n = (int)items_.size();
    const float subH = 38.0f * s;
    r.Rect(x, y, W, subH, C(RGBA(0, 0, 0, 240)));
    float lh = r.LineHeight(FONT_ITEM);
    int selNum = 0, selTotal = 0;
    for (int i = 0; i < n; ++i) {
        if (!Selectable(i)) continue;
        ++selTotal;
        if (i <= lv.sel) ++selNum;
    }
    std::string cnt = Fmt("%d / %d", selNum, selTotal);
    float sh = r.LineHeight(FONT_SMALL);
    r.Text(x + W - pad, y + (subH - sh) * 0.5f, FONT_SMALL, cnt.c_str(), C(RGBA(200, 200, 200)), ALIGN_RIGHT);
    {
        float room = W - 2 * pad - r.TextWidth(FONT_SMALL, cnt.c_str()) - 12.0f * s;
        std::string t = !parentTitle_.empty() && r.TextWidth(FONT_ITEM, (parentTitle_ + " » " + title_).c_str()) <= room ? parentTitle_ + " » " + title_ : title_;
        float tsz = (std::max)(kMinTextSize, (std::min)(1.0f, room / (std::max)(1.0f, r.TextWidth(FONT_ITEM, t.c_str()))));
        r.Text(x + pad, y + (subH - r.LineHeight(FONT_ITEM, tsz)) * 0.5f, FONT_ITEM, CutTo(r, FONT_ITEM, t, room, tsz).c_str(), C(th.accent), ALIGN_LEFT, tsz);
    }
    y += subH;

    // --- items ---
    const float itemH = 38.0f * s;
    const int fits = (int)((r.Height() - y - 26.0f * s - 20.0f * s) / itemH);
    const int rows = (std::max)(4, (std::min)(maxVisible, fits));
    if (lv.sel < lv.scroll) lv.scroll = lv.sel;
    if (lv.sel >= lv.scroll + rows) lv.scroll = lv.sel - rows + 1;
    if (lv.scroll > n - rows) lv.scroll = n - rows;
    if (lv.scroll < 0) lv.scroll = 0;
    int visible = n - lv.scroll < rows ? n - lv.scroll : rows;
    const float listTop = y;

    r.Rect(x, y, W, itemH * visible, C(RGBA(0, 0, 0, 175)));
    float targetY = y + (lv.sel - lv.scroll) * itemH;
    if (hlY_ < 0) hlY_ = targetY;
    float k = dt * 22.0f;
    hlY_ += (targetY - hlY_) * (k > 1.0f ? 1.0f : k);
    if (n > 0) r.Rect(x, hlY_, W, itemH, C(RGBA(245, 245, 245, 245)));

    for (int v = 0; v < visible; ++v) {
        int i = lv.scroll + v;
        const Item& it = items_[i];
        float iy = y + v * itemH;
        bool sel = (i == lv.sel);
        DWORD fg = sel ? RGBA(15, 15, 15) : RGBA(245, 245, 245);
        const RowText rt = FitRow(r, it, sel);
        float ty2 = iy + (itemH - r.LineHeight(FONT_ITEM, rt.size)) * 0.5f;
        if (it.kind == K_SECTION) {
            r.Rect(x, iy, W, itemH, C(RGBA(0, 0, 0, 120)));
            r.Rect(x + pad, iy + itemH * 0.5f, W - 2 * pad, 1.0f * s + 0.5f, C(Fade(th.accent, 0.5f)));
            float tw2 = r.TextWidth(FONT_SMALL, it.label.c_str()) + 2 * pad;
            r.Rect(x + (W - tw2) * 0.5f, iy + 4 * s, tw2, itemH - 8 * s, C(RGBA(10, 10, 12, 255)));
            r.Text(x + W * 0.5f, iy + (itemH - sh) * 0.5f, FONT_SMALL, it.label.c_str(), C(th.accent), ALIGN_CENTER);
            continue;
        }
        if (sel) r.Rect(x, iy, 4.0f * s, itemH, C(th.accent));
        r.Text(x + pad, ty2, FONT_ITEM, rt.label.c_str(), C(fg), ALIGN_LEFT, rt.size);
        float rx = x + W - pad;
        switch (it.kind) {
        case K_TOGGLE: {
            float b = 18.0f * s, bx = rx - b, by = iy + (itemH - b) * 0.5f;
            DWORD frame = sel ? RGBA(20, 20, 20) : RGBA(230, 230, 230);
            r.Rect(bx, by, b, b, C(frame));
            r.Rect(bx + 2 * s, by + 2 * s, b - 4 * s, b - 4 * s, C(sel ? RGBA(245, 245, 245) : RGBA(25, 25, 28)));
            if (it.on) r.Rect(bx + 4 * s, by + 4 * s, b - 8 * s, b - 8 * s, C(th.accent == RGBA(225, 225, 225) ? RGBA(40, 200, 90) : th.accent));
            break;
        }
        case K_SUB: {
            float tx = rx - 8 * s, cy = iy + itemH * 0.5f, h2 = 6.0f * s;
            r.Tri(tx, cy - h2, tx + 8 * s, cy, tx, cy + h2, C(fg));
            if (!it.value.empty())
                r.Text(tx - 10 * s, ty2, FONT_ITEM, rt.value.c_str(), C(sel ? RGBA(40, 40, 40) : RGBA(170, 200, 255)), ALIGN_RIGHT, rt.size);
            break;
        }
        case K_VALUE:
        case K_ACTION:
        case K_INFO: {
            if (it.value.empty()) break;
            DWORD vc = it.kind == K_INFO ? (sel ? RGBA(40, 40, 40) : RGBA(170, 200, 255)) : fg;
            if (it.kind == K_VALUE && sel) {
                float h2 = 5.5f * s, cy = iy + itemH * 0.5f, aw2 = 7.0f * s;
                r.Tri(rx - aw2, cy - h2, rx, cy, rx - aw2, cy + h2, C(fg));             // >
                float vw = r.Text(rx - aw2 - 6 * s, ty2, FONT_ITEM, rt.value.c_str(), C(vc), ALIGN_RIGHT, rt.size);
                float lx = rx - aw2 - 6 * s - vw - 6 * s;
                r.Tri(lx, cy - h2, lx, cy + h2, lx - aw2, cy, C(fg));                   // <
            } else {
                r.Text(rx, ty2, FONT_ITEM, rt.value.c_str(), C(vc), ALIGN_RIGHT, rt.size);
            }
            break;
        }
        default: break;
        }
    }
    y += itemH * visible;

    // --- footer with scroll arrows ---
    const float footH = 26.0f * s;
    r.Rect(x, y, W, footH, C(RGBA(0, 0, 0, 240)));
    float cx = x + W * 0.5f, cy = y + footH * 0.5f, aw = 7.0f * s, ah = 5.0f * s;
    bool canUp = lv.scroll > 0, canDown = lv.scroll + visible < n;
    r.Tri(cx - aw, cy - 2 * s, cx + aw, cy - 2 * s, cx, cy - 2 * s - ah, C(canUp ? RGBA(255, 255, 255) : RGBA(90, 90, 90)));
    r.Tri(cx - aw, cy + 2 * s, cx, cy + 2 * s + ah, cx + aw, cy + 2 * s, C(canDown ? RGBA(255, 255, 255) : RGBA(90, 90, 90)));
    r.Text(x + W - pad, y + (footH - sh) * 0.5f, FONT_SMALL, "v" HP2MENU_VERSION, C(RGBA(120, 120, 120)), ALIGN_RIGHT);
    y += footH;

    // --- description ---
    if (n > 0) {
        const Item& it = items_[lv.sel];
        std::string text = it.desc;
        if (it.kind != K_SECTION && FitRow(r, it, true).cut)  // the row shows only a part: the full text comes first here
            text = it.label + (it.value.empty() ? "" : ": " + it.value) + (text.empty() ? "" : "\n" + text);
        if (!text.empty()) {
            auto lines = Wrap(r, FONT_SMALL, text, W - 2 * pad);
            float dx = x, dy = y + 6.0f * s, margin = 12.0f * s;
            auto boxH = [&]() { return 3.0f * s + sh * lines.size() + 16.0f * s; };
            if (dy + boxH() > r.Height() - margin) {  // no room below the menu: beside it, next to the list
                float side = rightSide ? x - 8.0f * s - W : x + W + 8.0f * s;
                if (side >= 0.0f && side + W <= r.Width()) dx = side, dy = listTop;
                size_t maxLines = (size_t)(std::max)(1.0f, (r.Height() - margin - dy - 19.0f * s) / sh);
                if (lines.size() > maxLines) {
                    lines.resize(maxLines);
                    lines.back() = CutTo(r, FONT_SMALL, lines.back() + " ....", W - 2 * pad, 1.0f);
                }
            }
            r.Rect(dx, dy, W, 3.0f * s, C(th.accent));
            r.Rect(dx, dy + 3.0f * s, W, boxH() - 3.0f * s, C(RGBA(0, 0, 0, 210)));
            float ly = dy + 11.0f * s;
            for (auto& l : lines) {
                r.Text(dx + pad, ly, FONT_SMALL, l.c_str(), C(RGBA(235, 235, 235)));
                ly += sh;
            }
        }
    }
}

void Menu::DrawToasts(Renderer& r, double now) {
    const float s = r.Scale();
    const Theme& th = kThemes[(theme >= 0 && theme < kThemeCount) ? theme : 0];
    for (auto& t : toasts_)
        if (t.t < 0) t.t = now;
    for (size_t i = 0; i < toasts_.size();)
        if (now - toasts_[i].t > toasts_[i].life) toasts_.erase(toasts_.begin() + i);
        else ++i;

    const float W = 400.0f * s, pad = 12.0f * s, sh = r.LineHeight(FONT_SMALL);
    float x = rightSide ? 50.0f * s : r.Width() - 50.0f * s - W;
    float y = r.Height() * 0.62f;
    for (int i = (int)toasts_.size() - 1; i >= 0; --i) {
        const Toast& t = toasts_[i];
        const double life = t.life;
        double age = now - t.t;
        float a = 1.0f;
        if (age < 0.15) a = (float)(age / 0.15);
        if (age > life - 0.5) a = (float)((life - age) / 0.5);
        auto lines = Wrap(r, FONT_SMALL, t.text, W - 2 * pad - 6 * s);
        float h = sh * lines.size() + 2 * pad;
        y -= h;
        r.Rect(x, y, W, h, Fade(RGBA(0, 0, 0, 215), a * 215 / 255.0f));
        r.Rect(x, y, 5.0f * s, h, Fade(th.accent, a));
        float ly = y + pad;
        for (auto& l : lines) {
            r.Text(x + pad + 6 * s, ly, FONT_SMALL, l.c_str(), Fade(RGBA(255, 255, 255), a));
            ly += sh;
        }
        y -= 6.0f * s;
    }
}
