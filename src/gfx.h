#pragma once
#include "common.h"

#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace gfx {

// ── lifecycle ────────────────────────────────────────────────────────────────
void Init();
void Shutdown();

// ── color ────────────────────────────────────────────────────────────────────
struct Color {
    int r = 0, g = 0, b = 0, a = 255;
};
inline Color C(int r, int g, int b, int a = 255) { return Color{r, g, b, a}; }
inline Color Alpha(Color c, int a) { c.a = a; return c; }
Color Lerp(const Color& a, const Color& b, float t);
Gdiplus::Color G(const Color& c);

struct Theme {
    // Neutral graphite base, warm ivory type, one brass signal colour.
    Color bg0        = C(10, 10, 11);
    Color bg1        = C(14, 14, 16);
    Color bg2        = C(19, 19, 21);
    Color surface    = C(21, 21, 23);
    Color surfaceHi  = C(27, 27, 30);
    Color surfaceAct = C(34, 34, 38);
    Color border     = C(42, 42, 47);
    Color borderHi   = C(58, 58, 64);
    Color text       = C(242, 239, 232);
    Color textDim    = C(167, 163, 154);
    Color textFaint  = C(112, 107, 99);
    Color accent     = C(217, 164, 91);
    Color accent2    = C(217, 164, 91);
    Color accentSoft = C(217, 164, 91, 38);
    Color success    = C(143, 176, 124);
    Color danger     = C(217, 119, 109);
    Color warning    = C(226, 184, 84);
    Color warn       = C(217, 164, 91);
    Color onAccent   = C(18, 18, 20);
    Color ivory      = C(237, 233, 225);
    Color ivoryHi    = C(249, 246, 239);
    Color onIvory    = C(18, 18, 20);
};
extern Theme T;

// ── easing / animation ───────────────────────────────────────────────────────
float Clamp01(float v);
float Lerp(float a, float b, float t);
float EaseOutCubic(float t);
float EaseOutQuint(float t);
float EaseInOutCubic(float t);
float EaseOutBack(float t);

struct Anim {
    float value = 0.0f;
    float target = 0.0f;
    float speed = 14.0f;
    void Set(float v) { value = target = v; }
    void Update(float dt) {
        if (value == target) return;
        value += (target - value) * (1.0f - std::exp(-speed * dt));
        if (std::fabs(target - value) < 0.0015f) value = target;
    }
    bool Settled() const { return value == target; }
};

// Critically-ish damped spring for motion that settles with a little life.
struct Spring {
    float value = 0.0f;
    float target = 0.0f;
    float velocity = 0.0f;
    float stiffness = 260.0f;
    float damping = 26.0f;

    Spring() = default;
    explicit Spring(float v) : value(v), target(v) {}

    void Set(float v) { value = target = v; velocity = 0.0f; }
    void Update(float dt) {
        dt = std::min(dt, 1.0f / 30.0f);
        const int steps = 2;
        const float h = dt / (float)steps;
        for (int i = 0; i < steps; i++) {
            float force = -stiffness * (value - target) - damping * velocity;
            velocity += force * h;
            value += velocity * h;
        }
        if (std::fabs(value - target) < 0.0004f && std::fabs(velocity) < 0.004f) {
            value = target;
            velocity = 0.0f;
        }
    }
    bool Settled() const { return value == target && velocity == 0.0f; }
};

// ── fonts ────────────────────────────────────────────────────────────────────
// px is in device pixels. mono selects a monospaced family.
std::unique_ptr<Gdiplus::Font> MakeFont(float px, int style = Gdiplus::FontStyleRegular,
                                        bool mono = false);
// Display face (Bahnschrift when available) for headings and large numerals.
std::unique_ptr<Gdiplus::Font> MakeDisplayFont(float px,
                                               int style = Gdiplus::FontStyleRegular);

// ── primitives (all coordinates in device pixels) ────────────────────────────
void FillRound(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius, const Color& c);
void StrokeRound(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius,
                 const Color& c, float width = 1.0f);
void GlowRound(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius,
               const Color& c, float spread = 10.0f, int steps = 5);
void FillRoundVGradient(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius,
                        const Color& top, const Color& bottom);
void FillRoundHGradient(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius,
                        const Color& left, const Color& right);

void Text(Gdiplus::Graphics& g, const std::wstring& s, Gdiplus::Font& f,
          const Gdiplus::RectF& r, const Color& c,
          Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear,
          Gdiplus::StringAlignment line = Gdiplus::StringAlignmentCenter,
          bool wrap = false,
          Gdiplus::StringTrimming trim = Gdiplus::StringTrimmingEllipsisCharacter);
void TextTracked(Gdiplus::Graphics& g, const std::wstring& s, Gdiplus::Font& f,
                 const Gdiplus::PointF& origin, const Color& c, float tracking);
// Draws with the same tight metric as MeasureTight so a caret or selection
// computed from MeasureTight lands exactly on the glyph boundary.
void TextTypo(Gdiplus::Graphics& g, const std::wstring& s, Gdiplus::Font& f,
              const Gdiplus::RectF& r, const Color& c,
              Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear,
              Gdiplus::StringAlignment line = Gdiplus::StringAlignmentCenter);
void TextGradient(Gdiplus::Graphics& g, const std::wstring& s, Gdiplus::Font& f,
                  const Gdiplus::RectF& r, const Color& left, const Color& right,
                  Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear);
Gdiplus::SizeF Measure(Gdiplus::Graphics& g, const std::wstring& s, Gdiplus::Font& f);
// Same measurement without the trailing padding; use where the result must
// line up with drawn glyph advances (caret and selection).
Gdiplus::SizeF MeasureTight(Gdiplus::Graphics& g, const std::wstring& s,
                            Gdiplus::Font& f);

// ── icons ────────────────────────────────────────────────────────────────────
enum class Icon {
    Check, Cross, ChevronDown, Folder, Minimize, Close, ArrowRight,
    Download, Shield, Box, Lock, Refresh
};
void DrawIcon(Gdiplus::Graphics& g, Icon icon, const Gdiplus::RectF& box,
              const Color& c, float strokeW = 1.8f);

// ── misc ─────────────────────────────────────────────────────────────────────
void SetSmooth(Gdiplus::Graphics& g);
void RoundPath(Gdiplus::GraphicsPath& out, const Gdiplus::RectF& r, float radius);

}  // namespace gfx
