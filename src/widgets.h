#pragma once
#include "gfx.h"

#include <functional>
#include <string>
#include <vector>

// Releases the shared GDI+ scratch surface. Must be called before
// GdiplusShutdown so no GDI+ object outlives the runtime.
void ShutdownWidgetScratch();

struct UiContext {
    HWND  hwnd = nullptr;
    float dpi = 1.0f;
    float dt = 1.0f / 60.0f;
    POINT mouse{};
    bool  lbutton = false;
    bool  shift = false;
    bool  ctrl = false;
    float alpha = 1.0f;
    SIZE  client{};
};

// ── single-line text field with caret, selection, clipboard and scrolling ────
class TextField {
public:
    enum class PathState { None, Valid, Invalid };

    void Layout(const Gdiplus::RectF& r, float dpi);
    void Paint(Gdiplus::Graphics& g, const UiContext& ctx);
    void Update(const UiContext& ctx);
    bool HandleMessage(UINT msg, WPARAM wp, LPARAM lp, const UiContext& ctx);

    void SetText(const std::wstring& s);
    std::wstring Text() const { return text_; }
    void SetPlaceholder(const std::wstring& s) { placeholder_ = s; }
    void SetIcon(gfx::Icon icon) { icon_ = icon; hasIcon_ = true; }
    void SetPathMode(bool on);
    void SetPathState(PathState s);
    void Focus(bool f);
    bool Focused() const { return focused_; }
    bool CaretOn() const;
    bool Animating() const;

    std::function<void()> onChange;
    std::function<void()> onSubmit;

private:
    void EnsureFonts();
    Gdiplus::RectF InnerRect() const;
    float TextWidth(size_t count) const;
    size_t CaretFromX(float x) const;
    void EnsureCaretVisible();
    void ResetBlink();
    void DeleteSelection();
    void Insert(const std::wstring& s);
    void Copy(bool cut);
    void Paste();

    Gdiplus::RectF rect_{};
    std::wstring text_;
    std::wstring placeholder_ = L"";
    size_t caret_ = 0;
    size_t anchor_ = 0;
    bool   dragging_ = false;
    bool   focused_ = false;
    bool   hasIcon_ = false;
    bool   pathMode_ = false;
    PathState pathState_ = PathState::None;
    gfx::Icon icon_ = gfx::Icon::Folder;
    float  dpi_ = 0.0f;
    float  scroll_ = 0.0f;
    float  blink_ = 0.0f;

    gfx::Anim hover_{0.0f, 0.0f, 16.0f};
    gfx::Anim focus_{0.0f, 0.0f, 18.0f};

    std::unique_ptr<Gdiplus::Font> font_;
    std::unique_ptr<Gdiplus::Font> iconFont_;
};

// ── animated dropdown, drawn as an in-window overlay ────────────────────────
class Dropdown {
public:
    void Layout(const Gdiplus::RectF& r, float dpi);
    void SetItems(std::vector<std::wstring> items);
    void SetSelected(int index);
    // Label and activity shown while the item list is empty.
    void SetEmptyState(std::wstring text, bool busy);
    int  Selected() const { return selected_; }

    void PaintControl(Gdiplus::Graphics& g, const UiContext& ctx);
    void PaintOverlay(Gdiplus::Graphics& g, const UiContext& ctx);
    void Update(const UiContext& ctx);
    bool HandleMessage(UINT msg, WPARAM wp, LPARAM lp, const UiContext& ctx);

    void Step(int dir);
    bool IsOpen() const { return open_; }
    // Screen-point lookup for cursor/hit routing while the menu is open.
    int HitTestItem(POINT p, const UiContext& ctx) const {
        return ItemAt(Gdiplus::PointF((float)p.x, (float)p.y), ctx);
    }
    float OverlayAmount() const { return openAnim_.value; }
    void Open();
    void Close();
    bool Animating() const;

    std::function<void(int)> onSelect;

private:
    void EnsureFonts();
    Gdiplus::RectF PanelRect(const UiContext& ctx) const;
    Gdiplus::RectF PrevRect() const;
    Gdiplus::RectF NextRect() const;
    int  ItemAt(Gdiplus::PointF p, const UiContext& ctx) const;
    void EnsurePendingVisible();
    void CommitSelection(int idx, bool animate);

    Gdiplus::RectF rect_{};
    std::vector<std::wstring> items_;
    int   selected_ = -1;
    int   pending_ = -1;
    int   hovered_ = -1;
    bool  open_ = false;
    bool  keyboardNav_ = false;
    float dpi_ = 0.0f;
    float scroll_ = 0.0f;
    float scrollTarget_ = 0.0f;
    float clock_ = 0.0f;
    POINT lastMouse_{-100000, -100000};
    std::wstring prevLabel_;
    std::wstring emptyText_ = L"Fetching builds";
    bool  emptyBusy_ = true;
    int   swapDir_ = 1;

    gfx::Anim hover_{0.0f, 0.0f, 16.0f};
    gfx::Anim openAnim_{0.0f, 0.0f, 20.0f};
    gfx::Anim itemHover_{0.0f, 0.0f, 18.0f};
    gfx::Anim pendingHover_{0.0f, 0.0f, 20.0f};
    gfx::Anim prevHover_{0.0f, 0.0f, 18.0f};
    gfx::Anim nextHover_{0.0f, 0.0f, 18.0f};
    gfx::Anim swap_{0.0f, 0.0f, 16.0f};
    gfx::Anim stepFlash_{0.0f, 0.0f, 12.0f};
    gfx::Spring openSpring_{0.0f};

    std::unique_ptr<Gdiplus::Font> font_;
    std::unique_ptr<Gdiplus::Font> mono_;
    std::unique_ptr<Gdiplus::Font> micro_;
};
