// HP2Menu - immediate-mode menu in the style of GTA V trainers (Menyoo).
// A page is a plain function that emits items every frame:
//
//   void CopsPage(Menu& m) {
//       m.Title("POLIZEI");
//       m.Toggle("Cops einfrieren", cfg.freeze, "Beschreibung ...");
//       if (m.Action("Sofort entkommen")) ...
//   }
#pragma once
#include "renderer.h"
#include "input.h"
#include <string>
#include <vector>

class Menu;
typedef void (*PageFn)(Menu&);

struct Theme {
    DWORD accent;
    DWORD accentDark;
    const char* name;
};
extern const Theme kThemes[];
extern const int kThemeCount;

class Menu {
public:
    // ---- items (inside a page function) ----
    void Title(const char* t);
    bool Action(const char* label, const char* desc = nullptr, const char* right = nullptr);
    bool Toggle(const char* label, bool& v, const char* desc = nullptr);
    bool Float(const char* label, float& v, float mn, float mx, float step, const char* fmt, const char* desc = nullptr);
    bool Int(const char* label, int& v, int mn, int mx, int step, const char* fmt, const char* desc = nullptr);
    bool List(const char* label, int& idx, const char* const* names, int count, const char* desc = nullptr);
    bool Sub(const char* label, PageFn page, const char* desc = nullptr, const char* right = nullptr);  // true when entered
    void Info(const char* label, const char* value, const char* desc = nullptr);
    // A section header. With foldSections (Menyoo style) the page shows each section as an entry that opens a
    // sub-level with just that section's items; the same page function runs again there and the menu filters.
    void Section(const char* label, const char* desc = nullptr);
    void EndSection();  // the following items belong to the page again, not to the last section

    // ---- frame ----
    void Frame(Renderer& r, const MenuInput& in, double now, float dt);  // build + input + draw
    void DrawToasts(Renderer& r, double now);
    bool IsOpen() const { return open_; }
    void Open(PageFn root);
    void Close();
    void Notify(const char* fmt, ...);
    std::vector<std::string> Problems(Renderer& r) const;  // texts of the current page that had to be cut (tools/menu_preview)
    void NotifyLong(double seconds, const char* text);  // a toast that stays longer (e.g. why a replay stopped)

    // ---- settings ----
    float posX = 50.0f, posY = 60.0f;  // 1080p units from the top-left (or top-right) corner
    bool rightSide = false;
    int theme = 0;
    int maxVisible = 13;  // fewer when the menu is scaled up and the screen has no room for them
    bool foldSections = true;

private:
    enum Kind { K_ACTION, K_TOGGLE, K_VALUE, K_SUB, K_INFO, K_SECTION };
    struct Item {
        Kind kind;
        std::string label, value, desc;
        bool on = false;
        int secCount = 0;       // section entry: hidden items counted for the preview
        bool autoDesc = false;  // section entry: description = preview of its items
    };
    struct Level { PageFn page; int sel; int scroll; std::string sec; int secOcc; };  // sec empty = whole page / overview
    struct Toast { std::string text; double t; double life; };

    Item& Add(Kind k, const char* label, const char* desc);
    bool Hidden(const char* label);  // section folding: the item belongs to a section that is not shown here
    bool Selected() const { return (int)items_.size() - 1 == stack_.back().sel; }
    bool Selectable(int i) const { return items_[i].kind != K_SECTION; }
    void Navigate(int dir);
    void Draw(Renderer& r, double now, float dt);
    std::vector<std::string> Wrap(Renderer& r, FontId f, const std::string& text, float width);
    // Room for one row: label on the left, value on the right. Shrinks both a little, then cuts with "...".
    struct RowText { std::string label, value; float size; bool cut; };
    RowText FitRow(Renderer& r, const Item& it, bool sel) const;
    float RowSideWidth(const Item& it, bool sel, float s) const;  // arrows, check box, spacing

    std::vector<Item> items_;
    std::vector<Level> stack_;
    std::vector<Toast> toasts_;
    std::string title_, parentTitle_;  // parent: the page a folded section belongs to
    const MenuInput* in_ = nullptr;
    PageFn pendingPush_ = nullptr;
    // section folding, per build pass
    int secEntry_ = -1;
    bool secHide_ = false, secFound_ = false, pendingSecSet_ = false;
    std::string pendingSec_;
    int pendingSecOcc_ = 0;
    std::vector<std::pair<std::string, int>> secSeen_;
    bool open_ = false;
    float hlY_ = -1.0f;
    float alpha_ = 0.0f;
};
