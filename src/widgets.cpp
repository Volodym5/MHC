#include "widgets.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwctype>

using namespace Gdiplus;

namespace {

// A private 8x8 surface for text measurement. It must be torn down before
// GdiplusShutdown, so it is owned through a pointer that ShutdownScratch()
// can delete; a function-local static Graphics would be destroyed after
// GDI+ is already shut down and crash the process on exit.
struct ScratchSurface {
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old = nullptr;
    Graphics* g = nullptr;

    ScratchSurface() {
        HDC screen = GetDC(nullptr);
        dc = CreateCompatibleDC(screen);
        bmp = CreateCompatibleBitmap(screen, 8, 8);
        if (dc && bmp) old = SelectObject(dc, bmp);
        if (dc) g = new Graphics(dc);
        if (screen) ReleaseDC(nullptr, screen);
    }
    ~ScratchSurface() {
        delete g;
        if (dc) {
            if (old) SelectObject(dc, old);
            if (bmp) DeleteObject(bmp);
            DeleteDC(dc);
        }
    }
};

ScratchSurface*& ScratchPtr() {
    static ScratchSurface* s = new ScratchSurface();
    return s;
}

Graphics& Scratch() { return *ScratchPtr()->g; }

bool InRect(const RectF& r, POINT p) {
    return p.x >= r.X && p.x < r.GetRight() && p.y >= r.Y && p.y < r.GetBottom();
}

bool InRect(const RectF& r, PointF p) {
    return p.X >= r.X && p.X < r.GetRight() && p.Y >= r.Y && p.Y < r.GetBottom();
}

std::wstring ClipboardText() {
    std::wstring out;
    if (!OpenClipboard(nullptr)) return out;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t* p = (const wchar_t*)GlobalLock(h);
        if (p) {
            out = p;
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}

void SetClipboardText(const std::wstring& s) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (h) {
        void* p = GlobalLock(h);
        if (p) {
            memcpy(p, s.c_str(), bytes);
            GlobalUnlock(h);
            SetClipboardData(CF_UNICODETEXT, h);
        }
    }
    CloseClipboard();
}

bool IsWordChar(wchar_t c) {
    return iswalnum(c) || c == L'_' || c == L'-' || c == L'.' || c == L'\\' || c == L'/';
}

}  // namespace

void ShutdownWidgetScratch() {
    delete ScratchPtr();
    ScratchPtr() = nullptr;
}

// ════════════════════════════════════════════════════════════════════════════
//  TextField
// ════════════════════════════════════════════════════════════════════════════

void TextField::EnsureFonts() {
    if (font_ && dpi_ > 0.0f) return;
    if (dpi_ <= 0.0f) return;
    font_ = gfx::MakeFont((pathMode_ ? 13.0f : 14.0f) * dpi_);
}

void TextField::SetPathMode(bool on) {
    if (pathMode_ == on) return;
    pathMode_ = on;
    font_.reset();
    if (dpi_ > 0.0f) EnsureFonts();
    EnsureCaretVisible();
}

void TextField::SetPathState(PathState s) {
    if (pathState_ == s) return;
    pathState_ = s;
}

void TextField::Layout(const RectF& r, float dpi) {
    rect_ = r;
    if (dpi != dpi_) {
        dpi_ = dpi;
        font_.reset();
    }
    EnsureFonts();
    EnsureCaretVisible();
}

RectF TextField::InnerRect() const {
    float left = rect_.X + (hasIcon_ ? 44.0f : 15.0f) * dpi_;
    float right = rect_.X + rect_.Width - 15.0f * dpi_;
    return RectF(left, rect_.Y, std::max(1.0f, right - left), rect_.Height);
}

float TextField::TextWidth(size_t count) const {
    if (!font_ || text_.empty()) return 0.0f;
    count = std::min(count, text_.size());
    if (count == 0) return 0.0f;
    // Boundary after `count` glyphs under the field's real draw layout, so the
    // caret meets the character instead of trailing it a little more with every
    // glyph to the right.
    return gfx::MeasurePrefix(Scratch(), text_, *font_, count);
}

size_t TextField::CaretFromX(float x) const {
    float local = x - InnerRect().X + scroll_;
    if (text_.empty()) return 0;
    // TextWidth is monotonic in the glyph count, so binary-search the boundary
    // just before the click instead of measuring every prefix. Keeps dragging a
    // selection responsive even on a long path.
    size_t lo = 0, hi = text_.size();
    while (lo < hi) {
        size_t mid = lo + (hi - lo + 1) / 2;
        if (TextWidth(mid) <= local) lo = mid;
        else hi = mid - 1;
    }
    size_t best = lo;
    float bestDist = std::fabs(TextWidth(lo) - local);
    if (lo < text_.size()) {
        float d = std::fabs(TextWidth(lo + 1) - local);
        if (d < bestDist) best = lo + 1;
    }
    return best;
}

void TextField::EnsureCaretVisible() {
    if (!font_) return;
    float innerW = InnerRect().Width;
    float caretX = TextWidth(caret_);
    float total = TextWidth(text_.size());
    if (caretX - scroll_ > innerW - 2.0f) scroll_ = caretX - innerW + 2.0f;
    if (caretX - scroll_ < 0.0f) scroll_ = caretX;
    float maxScroll = std::max(0.0f, total - innerW + 2.0f);
    scroll_ = std::max(0.0f, std::min(scroll_, maxScroll));
}

void TextField::ResetBlink() { blink_ = 0.0f; }

bool TextField::CaretOn() const {
    return focused_ && std::fmod(blink_, 1.06f) < 0.56f;
}

bool TextField::Animating() const {
    // Focus itself is not an animation: the caret blinks on the calm idle
    // clock, so a focused path field must not pin the loop at full rate.
    return !hover_.Settled() || !focus_.Settled() || dragging_;
}

void TextField::SetText(const std::wstring& s) {
    text_ = s;
    caret_ = anchor_ = text_.size();
    scroll_ = 0.0f;
    EnsureCaretVisible();
    ResetBlink();
}

void TextField::Focus(bool f) {
    if (focused_ == f) return;
    focused_ = f;
    focus_.target = f ? 1.0f : 0.0f;
    if (!f) dragging_ = false;
    ResetBlink();
}

void TextField::DeleteSelection() {
    if (caret_ == anchor_) return;
    size_t a = std::min(caret_, anchor_);
    size_t b = std::max(caret_, anchor_);
    text_.erase(a, b - a);
    caret_ = anchor_ = a;
    if (onChange) onChange();
    EnsureCaretVisible();
    ResetBlink();
}

void TextField::Insert(const std::wstring& s) {
    if (s.empty()) return;
    DeleteSelection();
    text_.insert(caret_, s);
    caret_ += s.size();
    anchor_ = caret_;
    if (onChange) onChange();
    EnsureCaretVisible();
    ResetBlink();
}

void TextField::Copy(bool cut) {
    if (caret_ == anchor_) return;
    size_t a = std::min(caret_, anchor_);
    size_t b = std::max(caret_, anchor_);
    SetClipboardText(text_.substr(a, b - a));
    if (cut) DeleteSelection();
}

void TextField::Paste() {
    std::wstring s = ClipboardText();
    std::wstring clean;
    for (wchar_t c : s) {
        if (c == L'\r' || c == L'\n' || c == L'\t') continue;
        if (c >= 32) clean.push_back(c);
    }
    Insert(clean);
}

void TextField::Update(const UiContext& ctx) {
    hover_.target = InRect(rect_, ctx.mouse) ? 1.0f : 0.0f;
    hover_.Update(ctx.dt);
    focus_.Update(ctx.dt);
    blink_ += ctx.dt;

    if (dragging_) {
        if (!ctx.lbutton) {
            dragging_ = false;
            ReleaseCapture();
        } else {
            PointF p((float)ctx.mouse.x, (float)ctx.mouse.y);
            size_t c = CaretFromX(p.X);
            if (c != caret_) {
                caret_ = c;
                EnsureCaretVisible();
                ResetBlink();
            }
        }
    }
}

void TextField::Paint(Graphics& g, const UiContext& ctx) {
    EnsureFonts();
    float dpi = dpi_;
    float radius = 9.0f * dpi;
    float hov = hover_.value;
    float foc = focus_.value;
    auto A = [&](gfx::Color c) { return gfx::Alpha(c, (int)std::lround(c.a * ctx.alpha)); };

    gfx::Color bg = gfx::Lerp(gfx::T.surface, gfx::T.surfaceHi,
                              std::max(hov * 0.7f, foc * 0.55f));
    gfx::FillRound(g, rect_, radius, A(bg));

    gfx::Color border = gfx::Lerp(gfx::T.border, gfx::T.borderHi, std::max(hov, foc));
    // With the path text now a single tone, an invalid target is carried by
    // the field chrome: a soft danger rim, the pulsing beacon and the
    // underline while editing.
    if (pathMode_ && pathState_ == PathState::Invalid)
        border = gfx::Lerp(border, gfx::T.danger, 0.5f);
    gfx::StrokeRound(g, rect_, radius, A(border), 1.0f);

    if (foc > 0.01f) {
        float full = rect_.Width - 12.0f * dpi;
        float w = full * gfx::EaseOutQuint(foc);
        RectF ul(rect_.X + (rect_.Width - w) * 0.5f, rect_.GetBottom() - 2.5f * dpi,
                 w, 2.0f * dpi);
        gfx::Color ulc = (pathMode_ && pathState_ == PathState::Invalid) ? gfx::T.danger
                                                                         : gfx::T.accent;
        gfx::FillRound(g, ul, 1.0f * dpi, A(ulc));
    }

    if (hasIcon_) {
        float is = 18.0f * dpi;
        RectF ib(rect_.X + 15.0f * dpi, rect_.Y + (rect_.Height - is) * 0.5f, is, is);
        gfx::Color ic = gfx::Lerp(gfx::T.textFaint, gfx::T.textDim, hov);
        if (pathMode_ && pathState_ == PathState::Valid)
            ic = gfx::Lerp(ic, gfx::T.accent, 0.55f);
        else if (pathMode_ && pathState_ == PathState::Invalid)
            ic = gfx::Lerp(ic, gfx::T.danger, 0.55f);
        gfx::DrawIcon(g, icon_, ib, A(ic), 1.6f * dpi);
    }

    RectF inner = InnerRect();
    g.SetClip(inner);

    float lineH = 20.0f * dpi;
    float textY = inner.Y + (inner.Height - lineH) * 0.5f;

    const bool breadcrumb = pathMode_ && !focused_ && !text_.empty();
    if (text_.empty()) {
        gfx::Text(g, placeholder_, *font_,
                  RectF(inner.X, inner.Y, inner.Width, inner.Height),
                  A(gfx::Alpha(gfx::T.textFaint, 225)), StringAlignmentNear, StringAlignmentCenter);
    } else if (breadcrumb) {
        // One continuous string keeps real typographic spacing. The path is
        // drawn in a single tone; the field's validity dot and underline carry
        // the state instead of recolouring part of the text.
        struct Part { std::wstring text; bool sep; size_t pos; };
        std::vector<Part> parts;
        std::wstring cur;
        size_t curPos = 0;
        for (size_t i = 0; i < text_.size(); ++i) {
            wchar_t c = text_[i];
            if (c == L'\\' || c == L'/') {
                if (!cur.empty()) { parts.push_back({cur, false, curPos}); cur.clear(); }
                parts.push_back({std::wstring(1, c), true, i});
                curPos = i + 1;
            } else {
                if (cur.empty()) curPos = i;
                cur.push_back(c);
            }
        }
        if (!cur.empty()) parts.push_back({cur, false, curPos});

        std::wstring display = text_;
        float fullW = gfx::Measure(g, text_, *font_).Width;
        if (fullW > inner.Width && !parts.empty()) {
            float ew = gfx::Measure(g, L"\u2026", *font_).Width;
            int start = (int)parts.size();
            float acc = ew;
            for (int i = (int)parts.size() - 1; i >= 0; --i) {
                float w = gfx::Measure(g, parts[i].text, *font_).Width;
                if (acc + w > inner.Width && start < (int)parts.size()) break;
                acc += w;
                start = i;
            }
            if (start > 0) {
                size_t cut = parts[start].pos;
                display = parts[start].sep
                              ? L"\u2026" + text_.substr(cut)
                              : L"\u2026\\" + text_.substr(cut);
            }
        }

        // One legible warm grey: the path never reads as disabled text, and
        // validity is carried by the underline and beacon rather than by
        // recolouring the string.
        gfx::Color c = gfx::Lerp(gfx::T.textDim, gfx::T.text, 0.34f);
        gfx::Text(g, display, *font_,
                  RectF(inner.X, inner.Y, inner.Width, inner.Height),
                  A(c), StringAlignmentNear, StringAlignmentCenter);
    } else {
        if (caret_ != anchor_) {
            size_t a = std::min(caret_, anchor_);
            size_t b = std::max(caret_, anchor_);
            float x1 = TextWidth(a) - scroll_;
            float x2 = TextWidth(b) - scroll_;
            RectF sel(inner.X + x1, textY + 1.0f * dpi, std::max(2.0f, x2 - x1),
                      lineH - 2.0f * dpi);
            gfx::FillRound(g, sel, 2.0f * dpi, A(gfx::Alpha(gfx::T.accent, 58)));
        }
        gfx::Text(g, text_, *font_,
                  RectF(inner.X - scroll_, inner.Y, 100000.0f, inner.Height),
                  A(gfx::T.text), StringAlignmentNear, StringAlignmentCenter,
                  false, StringTrimmingNone);
    }

    if (focused_ && std::fmod(blink_, 1.06f) < 0.56f) {
        float cx = inner.X + TextWidth(caret_) - scroll_;
        RectF caretRect(cx, textY + 1.0f * dpi, std::max(1.5f, 1.5f * dpi),
                        lineH - 2.0f * dpi);
        gfx::FillRound(g, caretRect, 0.75f * dpi, A(gfx::T.accent));
    }

    g.ResetClip();
}

bool TextField::HandleMessage(UINT msg, WPARAM wp, LPARAM lp, const UiContext& ctx) {
    switch (msg) {
    case WM_LBUTTONDOWN: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (!InRect(rect_, p)) return false;
        Focus(true);
        size_t c = CaretFromX((float)p.x);
        if (!ctx.shift) anchor_ = c;
        caret_ = c;
        dragging_ = true;
        SetCapture(ctx.hwnd);
        EnsureCaretVisible();
        ResetBlink();
        return true;
    }
    case WM_LBUTTONDBLCLK: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (!InRect(rect_, p)) return false;
        Focus(true);
        anchor_ = 0;
        caret_ = text_.size();
        EnsureCaretVisible();
        ResetBlink();
        return true;
    }
    case WM_LBUTTONUP:
        if (dragging_) {
            dragging_ = false;
            ReleaseCapture();
            return true;
        }
        return false;
    case WM_MOUSEMOVE:
        if (dragging_) {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            size_t c = CaretFromX((float)p.x);
            if (c != caret_) {
                caret_ = c;
                EnsureCaretVisible();
                ResetBlink();
            }
            return true;
        }
        return false;
    case WM_CHAR:
        if (!focused_) return false;
        if (wp >= 32 && wp != 127) {
            wchar_t c = (wchar_t)wp;
            Insert(std::wstring(1, c));
            return true;
        }
        return false;
    case WM_KEYDOWN:
        if (!focused_) return false;
        {
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            size_t len = text_.size();
            switch (wp) {
            case VK_LEFT: {
                size_t pos = caret_;
                if (caret_ != anchor_ && !shift) {
                    pos = std::min(caret_, anchor_);
                } else if (pos > 0) {
                    pos--;
                    if (ctrl) while (pos > 0 && !IsWordChar(text_[pos - 1])) pos--;
                    if (ctrl) while (pos > 0 && IsWordChar(text_[pos - 1])) pos--;
                }
                if (!shift) anchor_ = pos;
                caret_ = pos;
                EnsureCaretVisible();
                ResetBlink();
                return true;
            }
            case VK_RIGHT: {
                size_t pos = caret_;
                if (caret_ != anchor_ && !shift) {
                    pos = std::max(caret_, anchor_);
                } else if (pos < len) {
                    pos++;
                    if (ctrl) while (pos < len && IsWordChar(text_[pos])) pos++;
                    if (ctrl) while (pos < len && !IsWordChar(text_[pos])) pos++;
                }
                if (!shift) anchor_ = pos;
                caret_ = pos;
                EnsureCaretVisible();
                ResetBlink();
                return true;
            }
            case VK_HOME:
                if (!shift) anchor_ = 0;
                caret_ = 0;
                EnsureCaretVisible();
                ResetBlink();
                return true;
            case VK_END:
                if (!shift) anchor_ = len;
                caret_ = len;
                EnsureCaretVisible();
                ResetBlink();
                return true;
            case VK_BACK:
                if (caret_ != anchor_) {
                    DeleteSelection();
                } else if (caret_ > 0) {
                    text_.erase(caret_ - 1, 1);
                    caret_--;
                    anchor_ = caret_;
                    if (onChange) onChange();
                    EnsureCaretVisible();
                    ResetBlink();
                }
                return true;
            case VK_DELETE:
                if (caret_ != anchor_) {
                    DeleteSelection();
                } else if (caret_ < len) {
                    text_.erase(caret_, 1);
                    if (onChange) onChange();
                    EnsureCaretVisible();
                    ResetBlink();
                }
                return true;
            case VK_RETURN:
                if (onSubmit) onSubmit();
                return true;
            default:
                if (ctrl && (wp == 'A' || wp == 'a')) {
                    anchor_ = 0;
                    caret_ = len;
                    ResetBlink();
                    return true;
                }
                if (ctrl && (wp == 'C' || wp == 'c')) { Copy(false); return true; }
                if (ctrl && (wp == 'X' || wp == 'x')) { Copy(true); return true; }
                if (ctrl && (wp == 'V' || wp == 'v')) { Paste(); return true; }
                return false;
            }
        }
    }
    return false;
}

// ════════════════════════════════════════════════════════════════════════════
//  Dropdown
// ════════════════════════════════════════════════════════════════════════════

void Dropdown::EnsureFonts() {
    if (font_ && dpi_ > 0.0f) return;
    if (dpi_ <= 0.0f) return;
    font_ = gfx::MakeFont(14.0f * dpi_);
    mono_ = gfx::MakeFont(12.5f * dpi_, FontStyleRegular, true);
    micro_ = gfx::MakeFont(10.5f * dpi_, FontStyleRegular, true);
}

void Dropdown::Layout(const RectF& r, float dpi) {
    rect_ = r;
    if (dpi != dpi_) {
        dpi_ = dpi;
        font_.reset();
        mono_.reset();
        micro_.reset();
    }
    EnsureFonts();
}

void Dropdown::SetItems(std::vector<std::wstring> items) {
    items_ = std::move(items);
    prevLabel_.clear();
    swap_.Set(0.0f);
    scroll_ = scrollTarget_ = 0.0f;
    if (items_.empty()) {
        selected_ = -1;
        pending_ = -1;
        open_ = false;
        keyboardNav_ = false;
    } else {
        selected_ = std::max(0, std::min(selected_, (int)items_.size() - 1));
        pending_ = std::max(0, std::min(pending_, (int)items_.size() - 1));
    }
}

void Dropdown::SetSelected(int index) {
    if (items_.empty()) { selected_ = -1; return; }
    selected_ = std::max(0, std::min(index, (int)items_.size() - 1));
    pending_ = selected_;
}

void Dropdown::SetEmptyState(std::wstring text, bool busy) {
    emptyText_ = std::move(text);
    emptyBusy_ = busy;
}

void Dropdown::CommitSelection(int idx, bool animate) {
    if (items_.empty()) return;
    idx = std::max(0, std::min(idx, (int)items_.size() - 1));
    if (idx == selected_) {
        pending_ = idx;
        return;
    }
    int old = selected_;
    if (animate && old >= 0 && old < (int)items_.size()) {
        prevLabel_ = items_[old];
        swapDir_ = idx > old ? 1 : -1;
        swap_.value = 1.0f;
        swap_.target = 0.0f;
    } else {
        prevLabel_.clear();
    }
    selected_ = idx;
    pending_ = idx;
    stepFlash_.value = 1.0f;
    stepFlash_.target = 0.0f;
    if (onSelect) onSelect(idx);
}

void Dropdown::Step(int dir) {
    if (items_.empty() || dir == 0) return;
    int cur = selected_ >= 0 ? selected_ : 0;
    int next = std::max(0, std::min((int)items_.size() - 1, cur + dir));
    if (next == selected_) {
        // Boundary tap still gets a small answer.
        stepFlash_.value = 1.0f;
        stepFlash_.target = 0.0f;
        return;
    }
    CommitSelection(next, true);
}

RectF Dropdown::PrevRect() const {
    float dpi = dpi_ > 0 ? dpi_ : 1.0f;
    return RectF(rect_.X + 4.0f * dpi, rect_.Y, 28.0f * dpi, rect_.Height);
}

RectF Dropdown::NextRect() const {
    float dpi = dpi_ > 0 ? dpi_ : 1.0f;
    return RectF(rect_.GetRight() - 32.0f * dpi, rect_.Y, 28.0f * dpi, rect_.Height);
}

void Dropdown::Close() {
    open_ = false;
    hovered_ = -1;
    keyboardNav_ = false;
    itemHover_.target = 0.0f;
    pendingHover_.target = 0.0f;
}

void Dropdown::Open() {
    if (items_.empty() || open_) return;
    open_ = true;
    pending_ = selected_ >= 0 ? selected_ : 0;
    hovered_ = -1;
    keyboardNav_ = false;
    itemHover_.value = 0.0f;
    pendingHover_.Set(0.0f);
    scroll_ = scrollTarget_ = 0.0f;
    lastMouse_ = POINT{-100000, -100000};
    openSpring_.Set(0.0f);
    EnsurePendingVisible();
    scroll_ = scrollTarget_;  // Open already anchored on the current build.
}

bool Dropdown::Animating() const {
    // An open menu is static once its spring has settled. Leaving open_ out
    // here keeps a menu left open from running the full-rate frame path.
    return !hover_.Settled() || !openAnim_.Settled() || !itemHover_.Settled() ||
           !pendingHover_.Settled() || !prevHover_.Settled() || !nextHover_.Settled() ||
           !swap_.Settled() || !stepFlash_.Settled() || !openSpring_.Settled();
}

RectF Dropdown::PanelRect(const UiContext& ctx) const {
    float dpi = dpi_ > 0 ? dpi_ : 1.0f;
    float pad = 4.0f * dpi;
    float itemH = 32.0f * dpi;
    int visible = std::max(1, std::min((int)items_.size(), 3));
    float h = visible * itemH + pad * 2.0f;
    float y = rect_.GetBottom() + 7.0f * dpi;
    float limit = (float)ctx.client.cy - 10.0f * dpi;
    if (y + h > limit && rect_.Y - 7.0f * dpi - h > 8.0f * dpi)
        y = rect_.Y - 7.0f * dpi - h;
    return RectF(rect_.X, y, rect_.Width, h);
}

int Dropdown::ItemAt(PointF p, const UiContext& ctx) const {
    if (!open_ || items_.empty()) return -1;
    RectF panel = PanelRect(ctx);
    if (!InRect(panel, p)) return -1;
    float pad = 4.0f * dpi_;
    float itemH = 32.0f * dpi_;
    float local = p.Y - panel.Y - pad + scroll_;
    int idx = (int)std::floor(local / itemH);
    if (idx < 0 || idx >= (int)items_.size()) return -1;
    return idx;
}

void Dropdown::EnsurePendingVisible() {
    if (items_.empty()) return;
    float itemH = 32.0f * dpi_;
    int visible = std::max(1, std::min((int)items_.size(), 3));
    float viewH = visible * itemH;
    float maxScroll = std::max(0.0f, items_.size() * itemH - viewH);
    float top = std::max(0, pending_) * itemH;
    if (top - scrollTarget_ < 0.0f) scrollTarget_ = top;
    if (top + itemH - scrollTarget_ > viewH) scrollTarget_ = top + itemH - viewH;
    scrollTarget_ = std::max(0.0f, std::min(scrollTarget_, maxScroll));
}

void Dropdown::PaintControl(Graphics& g, const UiContext& ctx) {
    EnsureFonts();
    float dpi = dpi_;
    float radius = 9.0f * dpi;
    float hov = hover_.value;
    float open = gfx::Clamp01(openAnim_.value);
    float ph = gfx::Clamp01(prevHover_.value);
    float nh = gfx::Clamp01(nextHover_.value);
    float flash = gfx::Clamp01(stepFlash_.value);
    auto A = [&](gfx::Color c) { return gfx::Alpha(c, (int)std::lround(c.a * ctx.alpha)); };

    bool hasSel = selected_ >= 0 && selected_ < (int)items_.size();
    bool canPrev = !items_.empty() && selected_ > 0;
    bool canNext = !items_.empty() && selected_ >= 0 && selected_ < (int)items_.size() - 1;

    gfx::Color bg = gfx::Lerp(gfx::T.surface, gfx::T.surfaceHi,
                              std::max(hov, open * 0.7f));
    gfx::FillRound(g, rect_, radius, A(bg));

    gfx::Color border = gfx::Lerp(gfx::T.border, gfx::T.borderHi, std::max(hov, open));
    border = gfx::Lerp(border, gfx::T.accent, std::max(ph, nh) * 0.30f + open * 0.18f);
    gfx::StrokeRound(g, rect_, radius, A(border), 1.0f);

    if (open > 0.01f) {
        float full = rect_.Width - 12.0f * dpi;
        float w = full * gfx::EaseOutQuint(open);
        RectF ul(rect_.X + (rect_.Width - w) * 0.5f, rect_.GetBottom() - 2.5f * dpi,
                 w, 2.0f * dpi);
        gfx::FillRound(g, ul, 1.0f * dpi, A(gfx::T.accent));
    }

    // Quiet dividers frame the step arrows without turning them into buttons.
    float sepTop = rect_.Y + 12.0f * dpi;
    float sepH = rect_.Height - 24.0f * dpi;
    gfx::FillRound(g, RectF(rect_.X + 33.0f * dpi, sepTop, 1.0f * dpi, sepH),
                   0.5f * dpi, A(gfx::Alpha(gfx::T.border, 200)));
    gfx::FillRound(g, RectF(rect_.GetRight() - 34.0f * dpi, sepTop, 1.0f * dpi, sepH),
                   0.5f * dpi, A(gfx::Alpha(gfx::T.border, 200)));

    float arrowFade = 1.0f - open * 0.55f;
    auto arrow = [&](const RectF& zone, float h, float rot, bool enabled) {
        float cx = zone.X + zone.Width * 0.5f;
        float cy = zone.Y + zone.Height * 0.5f;
        float cs = 13.0f * dpi;
        gfx::Color c = enabled
                           ? gfx::Lerp(gfx::T.textFaint, gfx::T.text, std::max(h, flash * 0.65f))
                           : gfx::Alpha(gfx::T.textFaint, 70);
        if (enabled) c = gfx::Lerp(c, gfx::T.accent, flash * 0.55f);
        GraphicsState gs = g.Save();
        g.TranslateTransform(cx, cy);
        g.RotateTransform(rot);
        gfx::DrawIcon(g, gfx::Icon::ArrowRight,
                      RectF(-cs * 0.5f, -cs * 0.5f, cs, cs),
                      A(gfx::Alpha(c, (int)std::lround(c.a * arrowFade))), 1.7f * dpi);
        g.Restore(gs);
    };
    arrow(PrevRect(), ph, 180.0f, canPrev);
    arrow(NextRect(), nh, 0.0f, canNext);

    // Step counter at the right, before the dropdown chevron.
    float countRight = rect_.GetRight() - 56.0f * dpi;
    float countW = 44.0f * dpi;
    if (hasSel) {
        std::wstring a = std::to_wstring(selected_ + 1);
        std::wstring b = std::to_wstring(items_.size());
        while (a.size() < 2) a = L"0" + a;
        while (b.size() < 2) b = L"0" + b;
        std::wstring count = a + L"/" + b;
        gfx::Text(g, count, *micro_,
                  RectF(countRight - countW, rect_.Y, countW, rect_.Height),
                  A(gfx::Alpha(gfx::T.textFaint, 205)),
                  StringAlignmentFar, StringAlignmentCenter);
    }

    float chevX = rect_.GetRight() - 46.0f * dpi;
    float chevY = rect_.Y + rect_.Height * 0.5f;
    float cs = 13.0f * dpi;
    float rot = 180.0f * gfx::EaseOutCubic(open);
    gfx::Color cc = gfx::Lerp(gfx::T.textFaint, gfx::T.text, std::max(open, hov * 0.45f));
    GraphicsState cgs = g.Save();
    g.TranslateTransform(chevX, chevY);
    g.RotateTransform(rot);
    gfx::DrawIcon(g, gfx::Icon::ChevronDown, RectF(-cs * 0.5f, -cs * 0.5f, cs, cs),
                  A(gfx::Alpha(cc, (int)std::lround(cc.a * (0.75f + 0.25f * arrowFade)))),
                  1.7f * dpi);
    g.Restore(cgs);

    // Value line, clipped so the swap can slide cleanly.
    float labelX = rect_.X + 40.0f * dpi;
    float labelRight = countRight - countW - 6.0f * dpi;
    RectF labelClip(labelX, rect_.Y, std::max(1.0f, labelRight - labelX), rect_.Height);
    g.SetClip(labelClip);

    if (!hasSel) {
        std::wstring phs = items_.empty() ? emptyText_ : L"Select a version";
        gfx::Text(g, phs, *font_,
                  RectF(labelClip.X, rect_.Y, labelClip.Width, rect_.Height),
                  A(gfx::T.textFaint), StringAlignmentNear, StringAlignmentCenter);
        if (items_.empty() && emptyBusy_) {
            // The field is the only place the fetch is visible; three quiet
            // beats keep it feeling alive without adding a progress control.
            float tw = gfx::Measure(g, phs, *font_).Width;
            float dotR = 1.7f * dpi;
            float dx = labelClip.X + tw + 10.0f * dpi;
            for (int i = 0; i < 3; ++i) {
                float pulse = 0.5f + 0.5f * std::sin(clock_ * 4.6f - i * 0.72f);
                int da = (int)(55.0f + 170.0f * pulse);
                SolidBrush db(gfx::G(A(gfx::Alpha(gfx::T.accent, da))));
                g.FillEllipse(&db, dx + i * 8.0f * dpi - dotR, rect_.Y + rect_.Height * 0.5f - dotR,
                              dotR * 2.0f, dotR * 2.0f);
            }
        }
    } else {
        float sw = gfx::Clamp01(swap_.value);
        if (sw > 0.001f && !prevLabel_.empty()) {
            float prog = gfx::EaseOutCubic(1.0f - sw);
            float dir = (float)swapDir_;
            gfx::Text(g, prevLabel_, *mono_,
                      RectF(labelClip.X, labelClip.Y - dir * prog * 10.0f * dpi,
                            labelClip.Width, labelClip.Height),
                      A(gfx::Alpha(gfx::T.textDim, (int)(230.0f * (1.0f - prog)))),
                      StringAlignmentNear, StringAlignmentCenter);
            gfx::Text(g, items_[selected_], *mono_,
                      RectF(labelClip.X, labelClip.Y + dir * (1.0f - prog) * 10.0f * dpi,
                            labelClip.Width, labelClip.Height),
                      A(gfx::Alpha(gfx::T.ivoryHi, (int)(255.0f * prog))),
                      StringAlignmentNear, StringAlignmentCenter);
        } else {
            gfx::Color lc = gfx::Lerp(gfx::T.ivoryHi, gfx::T.accent, hov * 0.18f);
            gfx::Text(g, items_[selected_], *mono_,
                      RectF(labelClip.X, labelClip.Y, labelClip.Width, labelClip.Height),
                      A(lc), StringAlignmentNear, StringAlignmentCenter);
        }
    }
    g.ResetClip();
}

void Dropdown::PaintOverlay(Graphics& g, const UiContext& ctx) {
    float a = gfx::Clamp01(openAnim_.value) * ctx.alpha;
    if (a <= 0.002f) return;
    EnsureFonts();

    float dpi = dpi_;
    float pad = 4.0f * dpi;
    float itemH = 32.0f * dpi;
    RectF panel = PanelRect(ctx);
    float sv = openSpring_.value;
    panel.Offset(0.0f, -(1.0f - sv) * 6.0f * dpi);

    float scale = 0.985f + 0.015f * sv;
    GraphicsState pgs = g.Save();
    PointF anchor(panel.X + panel.Width * 0.5f, panel.Y);
    g.TranslateTransform(anchor.X, anchor.Y);
    g.ScaleTransform(scale, scale);
    g.TranslateTransform(-anchor.X, -anchor.Y);

    gfx::GlowRound(g, panel, 9.0f * dpi, gfx::Alpha(gfx::C(0, 0, 0), (int)(160 * a)),
                   14.0f * dpi, 5);
    gfx::FillRound(g, panel, 9.0f * dpi, gfx::Alpha(gfx::T.bg2, (int)(252 * a)));
    gfx::StrokeRound(g, panel, 9.0f * dpi, gfx::Alpha(gfx::T.borderHi, (int)(255 * a)), 1.0f);

    float contentH = items_.size() * itemH;
    float viewH = panel.Height - pad * 2.0f;
    float maxScroll = std::max(0.0f, contentH - viewH);
    scroll_ = std::max(0.0f, std::min(scroll_, maxScroll));

    g.SetClip(panel);
    for (int i = 0; i < (int)items_.size(); i++) {
        RectF row(panel.X + pad, panel.Y + pad - scroll_ + i * itemH,
                  panel.Width - pad * 2.0f, itemH);
        if (row.GetBottom() < panel.Y || row.Y > panel.GetBottom()) continue;

        bool isHover = !keyboardNav_ && (i == hovered_);
        bool isPending = keyboardNav_ && (i == pending_);
        bool isSel = (i == selected_);
        RectF inner(row.X + 2.0f * dpi, row.Y + 1.0f * dpi,
                    row.Width - 4.0f * dpi, row.Height - 2.0f * dpi);
        if (isHover && itemHover_.value > 0.01f) {
            gfx::FillRound(g, inner, 6.0f * dpi,
                           gfx::Alpha(gfx::T.surfaceAct, (int)(230 * itemHover_.value * a)));
        } else if (isSel) {
            gfx::FillRound(g, inner, 6.0f * dpi, gfx::Alpha(gfx::T.accent, (int)(24 * a)));
        }
        if (isPending && pendingHover_.value > 0.01f) {
            if (!isSel)
                gfx::FillRound(g, inner, 6.0f * dpi,
                               gfx::Alpha(gfx::T.accent,
                                          (int)(28 * pendingHover_.value * a)));
            gfx::StrokeRound(g, inner, 6.0f * dpi,
                             gfx::Alpha(gfx::T.accent,
                                        (int)((isSel ? 70 : 105) * pendingHover_.value * a)),
                             1.0f * dpi);
        }

        if (isSel) {
            RectF rail(row.X + 4.0f * dpi, row.Y + 8.0f * dpi,
                       2.0f * dpi, row.Height - 16.0f * dpi);
            gfx::FillRound(g, rail, 1.0f * dpi, gfx::Alpha(gfx::T.accent, (int)(215 * a)));
        }

        std::wstring idx = std::to_wstring(i + 1);
        while (idx.size() < 2) idx = L"0" + idx;
        gfx::Color ic = isSel ? gfx::T.accent
                              : isPending ? gfx::T.text
                                          : gfx::Alpha(gfx::T.textFaint,
                                                       (int)(150 + 70 * (isHover ? itemHover_.value : 0.0f)));
        gfx::Text(g, idx, *micro_,
                  RectF(row.X + 14.0f * dpi, row.Y, 22.0f * dpi, row.Height),
                  gfx::Alpha(ic, (int)(255 * a)), StringAlignmentNear, StringAlignmentCenter);

        gfx::Color tc = isSel ? gfx::T.accent
                              : isPending ? gfx::T.ivory
                                          : gfx::Lerp(gfx::T.textDim, gfx::T.text,
                                                      isHover ? itemHover_.value : 0.0f);
        gfx::Text(g, items_[i], *mono_,
                  RectF(row.X + 40.0f * dpi, row.Y, row.Width - 78.0f * dpi, row.Height),
                  gfx::Alpha(tc, (int)(255 * a)), StringAlignmentNear, StringAlignmentCenter);

        if (isSel) {
            float cs = 13.0f * dpi;
            RectF cb(row.GetRight() - 25.0f * dpi, row.Y + (row.Height - cs) * 0.5f, cs, cs);
            gfx::DrawIcon(g, gfx::Icon::Check, cb, gfx::Alpha(gfx::T.accent, (int)(220 * a)),
                          1.8f * dpi);
        }
    }

    // Soft edge masks tell the eye there is more list in that direction.
    if (maxScroll > 0.5f) {
        float fadeH = 12.0f * dpi;
        auto edgeFade = [&](const RectF& fr, bool top) {
            gfx::Color solid = gfx::Alpha(gfx::T.bg2, (int)(252 * a));
            gfx::Color clear = gfx::Alpha(gfx::T.bg2, 0);
            LinearGradientBrush b(fr, gfx::G(top ? solid : clear),
                                  gfx::G(top ? clear : solid),
                                  LinearGradientModeVertical);
            g.FillRectangle(&b, fr);
        };
        if (scroll_ > 0.5f)
            edgeFade(RectF(panel.X + pad, panel.Y + pad, panel.Width - pad * 2.0f, fadeH), true);
        if (scroll_ < maxScroll - 0.5f)
            edgeFade(RectF(panel.X + pad, panel.GetBottom() - pad - fadeH,
                           panel.Width - pad * 2.0f, fadeH),
                     false);
    }
    g.ResetClip();

    if (maxScroll > 0.5f) {
        float trackX = panel.GetRight() - 4.0f * dpi;
        float trackY = panel.Y + pad;
        float trackH = panel.Height - pad * 2.0f;
        float thumbH = std::max(20.0f * dpi, trackH * (viewH / contentH));
        float thumbY = trackY + (trackH - thumbH) * (scroll_ / maxScroll);
        gfx::FillRound(g, RectF(trackX, trackY, 3.0f * dpi, trackH), 1.5f * dpi,
                       gfx::Alpha(gfx::T.border, (int)(160 * a)));
        gfx::FillRound(g, RectF(trackX, thumbY, 3.0f * dpi, thumbH), 1.5f * dpi,
                       gfx::Alpha(gfx::T.borderHi, (int)(230 * a)));
    }
    g.Restore(pgs);
}

void Dropdown::Update(const UiContext& ctx) {
    clock_ += ctx.dt;
    hover_.target = (!open_ && InRect(rect_, ctx.mouse)) ? 1.0f : 0.0f;
    openAnim_.target = open_ ? 1.0f : 0.0f;
    openSpring_.target = open_ ? 1.0f : 0.0f;
    hover_.Update(ctx.dt);
    openAnim_.Update(ctx.dt);
    openSpring_.Update(ctx.dt);
    swap_.Update(ctx.dt);
    stepFlash_.Update(ctx.dt);

    bool canPrev = !items_.empty() && selected_ > 0;
    bool canNext = !items_.empty() && selected_ >= 0 && selected_ < (int)items_.size() - 1;
    prevHover_.target = (!open_ && canPrev && InRect(PrevRect(), ctx.mouse)) ? 1.0f : 0.0f;
    nextHover_.target = (!open_ && canNext && InRect(NextRect(), ctx.mouse)) ? 1.0f : 0.0f;
    prevHover_.Update(ctx.dt);
    nextHover_.Update(ctx.dt);

    if (open_) {
        bool mouseMoved = ctx.mouse.x != lastMouse_.x || ctx.mouse.y != lastMouse_.y;
        if (mouseMoved) {
            lastMouse_ = ctx.mouse;
            int h = ItemAt(PointF((float)ctx.mouse.x, (float)ctx.mouse.y), ctx);
            if (h != hovered_) {
                hovered_ = h;
                itemHover_.value = 0.0f;
                if (h >= 0) pending_ = h;  // Enter commits what the pointer is over.
            }
            // Moving onto a row hands control back to the pointer; leaving the
            // panel keeps the keyboard cursor where it was.
            if (h >= 0) keyboardNav_ = false;
        } else if (keyboardNav_) {
            hovered_ = -1;
            itemHover_.target = 0.0f;
        }
        itemHover_.target = hovered_ >= 0 ? 1.0f : 0.0f;

        float itemH = 32.0f * dpi_;
        int visible = std::max(1, std::min((int)items_.size(), 3));
        float maxScroll = std::max(0.0f, items_.size() * itemH - visible * itemH);
        scrollTarget_ = std::max(0.0f, std::min(scrollTarget_, maxScroll));
        float k = 1.0f - std::exp(-28.0f * ctx.dt);
        scroll_ += (scrollTarget_ - scroll_) * k;
        if (std::fabs(scrollTarget_ - scroll_) < 0.05f) scroll_ = scrollTarget_;
    } else {
        hovered_ = -1;
        keyboardNav_ = false;
        itemHover_.target = 0.0f;
        if (openAnim_.value < 0.01f) scroll_ = scrollTarget_ = 0.0f;
    }
    itemHover_.Update(ctx.dt);
    pendingHover_.target = (open_ && keyboardNav_ && pending_ >= 0) ? 1.0f : 0.0f;
    pendingHover_.Update(ctx.dt);
}

bool Dropdown::HandleMessage(UINT msg, WPARAM wp, LPARAM lp, const UiContext& ctx) {
    switch (msg) {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (open_) {
            if (InRect(rect_, p)) { Close(); return true; }
            int idx = ItemAt(PointF((float)p.x, (float)p.y), ctx);
            if (idx >= 0) {
                CommitSelection(idx, true);
                Close();
                return true;
            }
            Close();
            return false;
        }
        if (InRect(PrevRect(), p)) {
            Step(-1);
            return true;
        }
        if (InRect(NextRect(), p)) {
            Step(1);
            return true;
        }
        if (InRect(rect_, p)) {
            Open();
            return true;
        }
        return false;
    }
    case WM_MOUSEWHEEL: {
        if (!open_) return false;
        POINT sp{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        POINT cp = sp;
        ScreenToClient(ctx.hwnd, &cp);
        RectF panel = PanelRect(ctx);
        if (!InRect(panel, cp)) return false;
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        float itemH = 32.0f * dpi_;
        float contentH = items_.size() * itemH;
        float viewH = panel.Height - 8.0f * dpi_;
        float maxScroll = std::max(0.0f, contentH - viewH);
        scrollTarget_ -= (delta / 120.0f) * itemH * 1.5f;
        scrollTarget_ = std::max(0.0f, std::min(scrollTarget_, maxScroll));
        return true;
    }
    case WM_KEYDOWN:
        if (!open_) return false;
        switch (wp) {
        case VK_UP:
            keyboardNav_ = true;
            if (!items_.empty()) {
                pending_ = std::max(0, (pending_ < 0 ? 0 : pending_) - 1);
                EnsurePendingVisible();
            }
            return true;
        case VK_DOWN:
            keyboardNav_ = true;
            if (!items_.empty()) {
                pending_ = std::min((int)items_.size() - 1, (pending_ < 0 ? -1 : pending_) + 1);
                EnsurePendingVisible();
            }
            return true;
        case VK_LEFT:
            keyboardNav_ = true;
            if (!items_.empty()) {
                pending_ = std::max(0, (pending_ < 0 ? 0 : pending_) - 1);
                EnsurePendingVisible();
            }
            return true;
        case VK_RIGHT:
            keyboardNav_ = true;
            if (!items_.empty()) {
                pending_ = std::min((int)items_.size() - 1,
                                    (pending_ < 0 ? -1 : pending_) + 1);
                EnsurePendingVisible();
            }
            return true;
        case VK_HOME:
            keyboardNav_ = true;
            if (!items_.empty()) { pending_ = 0; EnsurePendingVisible(); }
            return true;
        case VK_END:
            keyboardNav_ = true;
            if (!items_.empty()) { pending_ = (int)items_.size() - 1; EnsurePendingVisible(); }
            return true;
        case VK_PRIOR:
        case VK_NEXT:
            keyboardNav_ = true;
            if (!items_.empty()) {
                int page = std::max(1, std::min((int)items_.size(), 3));
                pending_ = std::max(0, std::min((int)items_.size() - 1,
                                                (pending_ < 0 ? 0 : pending_) +
                                                    (wp == VK_PRIOR ? -page : page)));
                EnsurePendingVisible();
            }
            return true;
        case VK_RETURN:
            if (pending_ >= 0 && pending_ < (int)items_.size()) {
                CommitSelection(pending_, true);
                Close();
            }
            return true;
        case VK_ESCAPE:
            Close();
            return true;
        case VK_TAB:
            Close();
            return false;
        default:
            return false;
        }
    }
    return false;
}
