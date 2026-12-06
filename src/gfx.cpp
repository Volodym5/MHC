#include "gfx.h"

#include <algorithm>

#ifdef _MSC_VER
#pragma comment(lib, "gdiplus.lib")
#endif

using namespace Gdiplus;

namespace gfx {

namespace {
ULONG_PTR g_token = 0;

const wchar_t* Family(bool mono, bool display) {
    static const wchar_t* ui[]   = {L"Segoe UI Variable Text", L"Segoe UI", L"Tahoma", L"Arial"};
    static const wchar_t* disp[] = {L"Bahnschrift", L"Segoe UI Variable Display", L"Segoe UI",
                                    L"Tahoma", L"Arial"};
    static const wchar_t* mono_[]= {L"Cascadia Mono", L"Consolas", L"Courier New"};
    const wchar_t** list = mono ? mono_ : (display ? disp : ui);
    size_t n = mono ? 3 : (display ? 5 : 4);
    for (size_t i = 0; i < n; i++) {
        FontFamily ff(list[i]);
        if (ff.IsAvailable()) return list[i];
    }
    return L"Arial";
}

PointF P(const RectF& b, float x, float y) {
    return PointF(b.X + b.Width * x, b.Y + b.Height * y);
}
}  // namespace

Theme T;

void Init() {
    GdiplusStartupInput in;
    GdiplusStartup(&g_token, &in, nullptr);
}

void Shutdown() {
    if (g_token) {
        GdiplusShutdown(g_token);
        g_token = 0;
    }
}

float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
float Lerp(float a, float b, float t) { return a + (b - a) * t; }
float EaseOutCubic(float t) { t = Clamp01(t); float u = 1 - t; return 1 - u * u * u; }
float EaseOutQuint(float t) { t = Clamp01(t); float u = 1 - t; return 1 - u * u * u * u * u; }
float EaseInOutCubic(float t) {
    t = Clamp01(t);
    return t < 0.5f ? 4 * t * t * t : 1 - std::pow(-2 * t + 2, 3) / 2;
}
float EaseOutBack(float t) {
    t = Clamp01(t);
    const float c1 = 1.70158f, c3 = c1 + 1;
    float u = t - 1;
    return 1 + c3 * u * u * u + c1 * u * u;
}

Color Lerp(const Color& a, const Color& b, float t) {
    t = Clamp01(t);
    return Color{
        (int)std::lround(a.r + (b.r - a.r) * t),
        (int)std::lround(a.g + (b.g - a.g) * t),
        (int)std::lround(a.b + (b.b - a.b) * t),
        (int)std::lround(a.a + (b.a - a.a) * t)};
}

Gdiplus::Color G(const Color& c) { return Gdiplus::Color((BYTE)c.a, (BYTE)c.r, (BYTE)c.g, (BYTE)c.b); }

std::unique_ptr<Font> MakeFont(float px, int style, bool mono) {
    auto f = std::make_unique<Font>(Family(mono, px >= 26.0f), px, style, UnitPixel);
    if (f->GetLastStatus() != Ok)
        f = std::make_unique<Font>(L"Arial", px, style, UnitPixel);
    return f;
}

std::unique_ptr<Font> MakeDisplayFont(float px, int style) {
    auto f = std::make_unique<Font>(Family(false, true), px, style, UnitPixel);
    if (f->GetLastStatus() != Ok)
        f = std::make_unique<Font>(L"Arial", px, style, UnitPixel);
    return f;
}

void RoundPath(GraphicsPath& p, const RectF& r, float radius) {
    float d = std::min(radius, std::min(r.Width, r.Height) * 0.5f) * 2.0f;
    p.Reset();
    if (d <= 0.5f) {
        p.AddRectangle(r);
        return;
    }
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    p.CloseFigure();
}

void FillRound(Graphics& g, const RectF& r, float radius, const Color& c) {
    GraphicsPath p;
    RoundPath(p, r, radius);
    SolidBrush b(G(c));
    g.FillPath(&b, &p);
}

void StrokeRound(Graphics& g, const RectF& r, float radius, const Color& c, float width) {
    GraphicsPath p;
    RoundPath(p, r, radius);
    Pen pen(G(c), width);
    pen.SetLineJoin(LineJoinRound);
    g.DrawPath(&pen, &p);
}

void GlowRound(Graphics& g, const RectF& r, float radius, const Color& c,
               float spread, int steps) {
    for (int i = steps; i >= 1; i--) {
        float t = (float)i / (float)steps;
        int a = (int)(c.a * (1.0f - t) * (1.0f - t) * 0.55f);
        if (a <= 0) continue;
        RectF rr(r.X - t * spread, r.Y - t * spread,
                 r.Width + 2 * t * spread, r.Height + 2 * t * spread);
        StrokeRound(g, rr, radius + t * spread, Alpha(c, a), 1.0f + t * spread * 0.35f);
    }
}

void FillRoundVGradient(Graphics& g, const RectF& r, float radius,
                        const Color& top, const Color& bottom) {
    GraphicsPath p;
    RoundPath(p, r, radius);
    LinearGradientBrush b(r, G(top), G(bottom), LinearGradientModeVertical);
    g.FillPath(&b, &p);
}

void FillRoundHGradient(Graphics& g, const RectF& r, float radius,
                        const Color& left, const Color& right) {
    GraphicsPath p;
    RoundPath(p, r, radius);
    LinearGradientBrush b(r, G(left), G(right), LinearGradientModeHorizontal);
    g.FillPath(&b, &p);
}

void Text(Graphics& g, const std::wstring& s, Font& f, const RectF& r, const Color& c,
          StringAlignment align, StringAlignment line, bool wrap, StringTrimming trim) {
    StringFormat fmt;
    fmt.SetAlignment(align);
    fmt.SetLineAlignment(line);
    fmt.SetTrimming(trim);
    if (!wrap) fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    SolidBrush b(G(c));
    g.DrawString(s.c_str(), (INT)s.size(), &f, r, &fmt, &b);
}

void TextTracked(Graphics& g, const std::wstring& s, Font& f, const PointF& origin,
                 const Color& c, float tracking) {
    SolidBrush b(G(c));
    StringFormat fmt;
    fmt.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
    float x = origin.X;
    for (wchar_t ch : s) {
        std::wstring one(1, ch);
        RectF m;
        g.MeasureString(one.c_str(), 1, &f, PointF(0, 0), &fmt, &m);
        g.DrawString(one.c_str(), 1, &f, PointF(x, origin.Y), &fmt, &b);
        x += m.Width + tracking;
    }
}

float MeasurePrefix(Graphics& g, const std::wstring& s, Font& f, size_t count) {
    if (count == 0 || s.empty()) return 0.0f;
    count = std::min(count, s.size());

    // Measure with a default StringFormat, the same family used by Text(), and
    // ask for the region covered by the first `count` characters. That region's
    // right edge is exactly where the drawn string places the next glyph, so a
    // caret put there sits on the boundary instead of drifting left per glyph.
    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentNear);
    fmt.SetLineAlignment(StringAlignmentCenter);
    fmt.SetTrimming(StringTrimmingNone);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
    CharacterRange range(0, (INT)count);
    fmt.SetMeasurableCharacterRanges(1, &range);

    Region region;
    RectF layout(0.0f, 0.0f, 100000.0f, 10000.0f);
    Status st = g.MeasureCharacterRanges(s.c_str(), (INT)s.size(), &f, layout, &fmt,
                                         1, &region);
    if (st != Ok) return MeasureTight(g, s.substr(0, count), f).Width;
    RectF b;
    region.GetBounds(&b, &g);
    return b.GetRight();
}

void TextGradient(Graphics& g, const std::wstring& s, Font& f, const RectF& r,
                  const Color& left, const Color& right, StringAlignment align) {
    StringFormat fmt;
    fmt.SetAlignment(align);
    fmt.SetLineAlignment(StringAlignmentCenter);
    fmt.SetTrimming(StringTrimmingEllipsisCharacter);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    LinearGradientBrush b(r, G(left), G(right), LinearGradientModeHorizontal);
    g.DrawString(s.c_str(), (INT)s.size(), &f, r, &fmt, &b);
}

SizeF Measure(Graphics& g, const std::wstring& s, Font& f) {
    RectF r;
    StringFormat fmt;
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    g.MeasureString(s.c_str(), (INT)s.size(), &f, PointF(0, 0), &fmt, &r);
    return SizeF(r.Width, r.Height);
}

SizeF MeasureTight(Graphics& g, const std::wstring& s, Font& f) {
    RectF r;
    // True glyph advances, with none of the trailing padding that the default
    // measurement adds. Used for caret and selection geometry so the caret
    // meets the character instead of sitting a space-like gap past it.
    StringFormat fmt(StringFormat::GenericTypographic());
    g.MeasureString(s.c_str(), (INT)s.size(), &f, PointF(0, 0), &fmt, &r);
    return SizeF(r.Width, r.Height);
}

void DrawIcon(Graphics& g, Icon icon, const RectF& box, const Color& c, float sw) {
    Pen pen(G(c), sw);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    pen.SetLineJoin(LineJoinRound);
    float w = box.Width, h = box.Height;

    switch (icon) {
    case Icon::Check: {
        PointF pts[3] = {P(box, 0.20f, 0.53f), P(box, 0.42f, 0.75f), P(box, 0.80f, 0.27f)};
        g.DrawLines(&pen, pts, 3);
        break;
    }
    case Icon::Cross: {
        g.DrawLine(&pen, P(box, 0.27f, 0.27f), P(box, 0.73f, 0.73f));
        g.DrawLine(&pen, P(box, 0.73f, 0.27f), P(box, 0.27f, 0.73f));
        break;
    }
    case Icon::ChevronDown: {
        PointF pts[3] = {P(box, 0.28f, 0.40f), P(box, 0.50f, 0.62f), P(box, 0.72f, 0.40f)};
        g.DrawLines(&pen, pts, 3);
        break;
    }
    case Icon::Folder: {
        GraphicsPath p;
        p.AddLine(P(box, 0.14f, 0.30f), P(box, 0.42f, 0.30f));
        p.AddLine(P(box, 0.42f, 0.30f), P(box, 0.50f, 0.40f));
        p.AddLine(P(box, 0.50f, 0.40f), P(box, 0.86f, 0.40f));
        p.AddLine(P(box, 0.86f, 0.40f), P(box, 0.86f, 0.76f));
        p.AddLine(P(box, 0.86f, 0.76f), P(box, 0.14f, 0.76f));
        p.CloseFigure();
        g.DrawPath(&pen, &p);
        break;
    }
    case Icon::Minimize:
        g.DrawLine(&pen, P(box, 0.26f, 0.55f), P(box, 0.74f, 0.55f));
        break;
    case Icon::Close:
        g.DrawLine(&pen, P(box, 0.30f, 0.30f), P(box, 0.70f, 0.70f));
        g.DrawLine(&pen, P(box, 0.70f, 0.30f), P(box, 0.30f, 0.70f));
        break;
    case Icon::ArrowRight: {
        g.DrawLine(&pen, P(box, 0.22f, 0.50f), P(box, 0.76f, 0.50f));
        PointF pts[3] = {P(box, 0.54f, 0.29f), P(box, 0.76f, 0.50f), P(box, 0.54f, 0.71f)};
        g.DrawLines(&pen, pts, 3);
        break;
    }
    case Icon::Download: {
        g.DrawLine(&pen, P(box, 0.50f, 0.18f), P(box, 0.50f, 0.64f));
        PointF pts[3] = {P(box, 0.31f, 0.46f), P(box, 0.50f, 0.65f), P(box, 0.69f, 0.46f)};
        g.DrawLines(&pen, pts, 3);
        g.DrawLine(&pen, P(box, 0.24f, 0.78f), P(box, 0.76f, 0.78f));
        break;
    }
    case Icon::Shield: {
        GraphicsPath p;
        p.AddLine(P(box, 0.50f, 0.14f), P(box, 0.82f, 0.28f));
        p.AddLine(P(box, 0.82f, 0.28f), P(box, 0.78f, 0.62f));
        p.AddLine(P(box, 0.78f, 0.62f), P(box, 0.50f, 0.84f));
        p.AddLine(P(box, 0.50f, 0.84f), P(box, 0.22f, 0.62f));
        p.AddLine(P(box, 0.22f, 0.62f), P(box, 0.18f, 0.28f));
        p.CloseFigure();
        g.DrawPath(&pen, &p);
        PointF pts[3] = {P(box, 0.36f, 0.48f), P(box, 0.46f, 0.58f), P(box, 0.64f, 0.38f)};
        g.DrawLines(&pen, pts, 3);
        break;
    }
    case Icon::Box: {
        PointF top[4] = {P(box, 0.50f, 0.14f), P(box, 0.84f, 0.33f), P(box, 0.50f, 0.52f), P(box, 0.16f, 0.33f)};
        g.DrawPolygon(&pen, top, 4);
        g.DrawLine(&pen, P(box, 0.16f, 0.33f), P(box, 0.16f, 0.66f));
        g.DrawLine(&pen, P(box, 0.84f, 0.33f), P(box, 0.84f, 0.66f));
        g.DrawLine(&pen, P(box, 0.16f, 0.66f), P(box, 0.50f, 0.86f));
        g.DrawLine(&pen, P(box, 0.84f, 0.66f), P(box, 0.50f, 0.86f));
        g.DrawLine(&pen, P(box, 0.50f, 0.52f), P(box, 0.50f, 0.86f));
        break;
    }
    case Icon::Lock: {
        RectF body(box.X + w * 0.20f, box.Y + h * 0.45f, w * 0.60f, h * 0.38f);
        g.DrawRectangle(&pen, body);
        g.DrawArc(&pen, box.X + w * 0.32f, box.Y + h * 0.20f, w * 0.36f, h * 0.42f, 180, 180);
        break;
    }
    case Icon::Refresh: {
        g.DrawArc(&pen, box.X + w * 0.18f, box.Y + h * 0.18f, w * 0.64f, h * 0.64f, 40, 290);
        PointF pts[3] = {P(box, 0.70f, 0.10f), P(box, 0.84f, 0.30f), P(box, 0.60f, 0.32f)};
        g.DrawLines(&pen, pts, 3);
        break;
    }
    }
}

void SetSmooth(Graphics& g) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
}

}  // namespace gfx
