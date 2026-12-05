#include "common.h"
#include "gdfinder.h"
#include "gfx.h"
#include "widgets.h"
#include "worker.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cwctype>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#endif

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

using namespace Gdiplus;

namespace {

constexpr wchar_t kClass[] = L"MHCWindow";
constexpr wchar_t kTitle[] = L"Mega Hack Patcher";

// The boot screen runs on a fixed, predicted clock. Discovery, the build fetch
// and the warm folder index keep resolving behind the menu if they are slow,
// but they never extend the loading screen.
constexpr float kIntroRevealAt = 1.00f;

// The picker's entrance is time-driven and long enough to read as motion at
// both 60 and 144 Hz: a 200 ms rise is twelve frames at 60 Hz, where a 140 ms
// tween only had eight and looked like a pop followed by a stall as its curve
// flattened out.
constexpr float kPickerOpenDur = 0.20f;
constexpr float kPickerCloseDur = 0.13f;
constexpr float kPickerRise = 22.0f;  // logical px the sheet travels upward

// Result notifications linger long enough to read, then leave on their own.
// Hovering the card pauses this clock so the actions stay reachable.
constexpr float kToastLinger = 5.2f;

constexpr UINT WM_APP_VERSIONS = WM_APP + 1;
constexpr UINT WM_APP_FOLDER   = WM_APP + 2;
constexpr UINT WM_APP_PROGRESS = WM_APP + 3;
constexpr UINT WM_APP_DONE     = WM_APP + 4;
constexpr UINT WM_APP_PICKER   = WM_APP + 5;
constexpr UINT WM_APP_PICKER_WARM = WM_APP + 6;

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

bool InRect(const RectF& r, POINT p) {
    return p.x >= r.X && p.x < r.GetRight() && p.y >= r.Y && p.y < r.GetBottom();
}
bool InRect(const RectF& r, float x, float y) {
    return x >= r.X && x < r.GetRight() && y >= r.Y && y < r.GetBottom();
}

// A rounded-rectangle perimeter sampled into points, used to draw an element's
// outline progressively as the menu materialises.
std::vector<PointF> RoundRectOutline(const RectF& r, float radius) {
    std::vector<PointF> pts;
    const float x = r.X, y = r.Y, w = r.Width, h = r.Height;
    const float rad = std::max(0.0f, std::min(radius, std::min(w, h) * 0.5f));
    const float step = 3.0f;

    auto line = [&](float x0, float y0, float x1, float y1) {
        const float dx = x1 - x0, dy = y1 - y0;
        const int n = std::max(1, (int)std::ceil(std::sqrt(dx * dx + dy * dy) / step));
        for (int i = 0; i < n; ++i)
            pts.push_back(PointF(x0 + dx * (float)i / (float)n,
                                 y0 + dy * (float)i / (float)n));
    };
    auto arc = [&](float cx, float cy, float a0, float a1) {
        const int n = std::max(2, (int)std::ceil(std::fabs(a1 - a0) / 8.0f));
        for (int i = 0; i < n; ++i) {
            const float a = (a0 + (a1 - a0) * (float)i / (float)n) * 3.14159265f / 180.0f;
            pts.push_back(PointF(cx + std::cos(a) * rad, cy + std::sin(a) * rad));
        }
    };

    line(x + rad, y, x + w - rad, y);
    arc(x + w - rad, y + rad, -90.0f, 0.0f);
    line(x + w, y + rad, x + w, y + h - rad);
    arc(x + w - rad, y + h - rad, 0.0f, 90.0f);
    line(x + w - rad, y + h, x + rad, y + h);
    arc(x + rad, y + h - rad, 90.0f, 180.0f);
    line(x, y + h - rad, x, y + rad);
    arc(x + rad, y + rad, 180.0f, 270.0f);
    pts.push_back(pts.front());
    return pts;
}

// Draws the first `progress` portion of a rounded outline, with a soft glow
// and a bright head so the line reads as a drawing pen.
void PaintOutlineTrace(Graphics& g, const RectF& r, float radius, float progress,
                       int alpha, float width, float dpi) {
    if (progress <= 0.002f || alpha <= 2) return;
    std::vector<PointF> pts = RoundRectOutline(r, radius);
    const int n = (int)pts.size();
    int k = (int)std::lround(gfx::Clamp01(progress) * (float)(n - 1));
    if (k < 1) k = 1;

    Pen glow(gfx::G(gfx::Alpha(gfx::T.accent, alpha / 5)), width * 4.0f);
    glow.SetLineJoin(LineJoinRound);
    glow.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawLines(&glow, pts.data(), k + 1);

    Pen pen(gfx::G(gfx::Alpha(gfx::T.accent, alpha)), width);
    pen.SetLineJoin(LineJoinRound);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawLines(&pen, pts.data(), k + 1);

    const PointF h = pts[std::min(k, n - 1)];
    const int ha = std::min(255, alpha + 110);
    const float hr = 5.0f * dpi;
    SolidBrush halo(gfx::G(gfx::Alpha(gfx::T.accent, ha / 4)));
    g.FillEllipse(&halo, h.X - hr, h.Y - hr, hr * 2.0f, hr * 2.0f);
    const float hd = 1.6f * dpi;
    SolidBrush head(gfx::G(gfx::Alpha(gfx::T.ivory, ha)));
    g.FillEllipse(&head, h.X - hd, h.Y - hd, hd * 2.0f, hd * 2.0f);
}

std::wstring Trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) a++;
    while (b > a && iswspace(s[b - 1])) b--;
    return s.substr(a, b - a);
}

std::wstring FriendlyStage(const std::wstring& s) {
    if (s == L"PREPARING") return L"Preparing";
    if (s == L"DOWNLOADING") return L"Downloading patch";
    if (s == L"UNPACKING") return L"Unpacking archive";
    if (s == L"PATCHING") return L"Applying patches";
    if (s == L"PACKING") return L"Packaging mod";
    if (s == L"VERIFYING") return L"Verifying archive";
    if (s == L"LICENSE") return L"Writing license";
    if (s == L"COMPLETE") return L"Complete";
    if (s == L"FAILED") return L"Failed";
    return s.empty() ? L"Working" : s;
}

class App {
public:
    explicit App(HINSTANCE inst) : inst_(inst) {}

    bool Create();
    int Run();
    bool Frame(bool forcePaint = false);

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT, WPARAM, LPARAM);

    float S(float v) const { return v * scale_; }
    void RebuildFonts();
    void Layout();
    void LayoutModal();
    void EnsureBackbuffer(int w, int h);
    void EnsureBackground(int w, int h);
    void EnsureStill(int w, int h);
    void Render(HDC target);
    int  StepForStage(const std::wstring& s) const;

    void PaintBackground(HDC dc);
    void PaintTitleBar(Graphics& g, float a);
    void PaintStatus(Graphics& g, float a);
    void PaintSignalGuide(Graphics& g, float a);
    void PaintSignalTrace(Graphics& g, float a);
    void PaintSignalLayer(Graphics& g, float a);
    void PaintForm(Graphics& g, const UiContext& ctx);
    void PaintRevealWireframes(Graphics& g, float rv);
    void PaintFormLabel(Graphics& g, const RectF& r, const wchar_t* index,
                        const wchar_t* label, float alpha);
    void PaintRunButton(Graphics& g, float a);
    void PaintBrowseButton(Graphics& g, float a);
    void PaintModal(Graphics& g);
    void PaintPicker(Graphics& g);
    void PaintIntro(Graphics& g);
    void PaintIntroMark(Graphics& g, const PointF& c, float alpha, float scale);
    float IntroReveal() const;
    bool IntroBlocking() const;
    void StartVersionsFetch(bool force = false);
    void WarmPicker(const fs::path& dir);
    void PaintButtonFace(Graphics& g, const RectF& r, bool primary,
                         const std::wstring& label, float hover, bool enabled, float alpha,
                         gfx::Icon icon, bool hasIcon);

    std::wstring StateWord() const;
    std::wstring StateLine() const;
    std::wstring BuildTag() const;
    gfx::Color StateColor() const;

    UiContext MakeContext(float dt) const;
    bool Tick(float dt);
    float Ease(float delay, float dur) const;

    void StartRun();
    void BrowseFolder();
    void OpenPicker();
    void ClosePicker();
    void LayoutPicker();
    void PickerLoadDir(const fs::path& dir);
    void PickerLoadDrives();
    void PickerGoUp();
    void PickerEnter(int index);
    void PickerConfirm();
    void PickerEnsureVisible();
    void PickerTypeAhead(wchar_t ch);
    int  PickerRowAt(POINT p) const;
    struct ScrollGeo { bool active = false; float trackY = 0, trackH = 0, thumbH = 0, thumbY = 0; };
    ScrollGeo PickerScrollGeometry() const;
    void PickerScrollDragTo(int y);
    bool PickerCanUse() const;
    bool FolderIsValid() const;
    static fs::path ResolveModsDir(const fs::path& dir);
    void ShowError(const std::wstring& title, const std::wstring& detail,
                   bool fault = true);
    void OpenOutput();
    void SetFocusIndex(int idx, bool keyboard);
    void ActivateFocused();
    void CloseModal();

    HINSTANCE inst_ = nullptr;
    HWND hwnd_ = nullptr;
    float scale_ = 1.0f;
    float width_ = 0.0f, height_ = 0.0f;
    float t_ = 0.0f;
    bool active_ = true;

    std::unique_ptr<Font> fSub_, fLabel_, fButton_, fSmall_, fMono_, fDetail_,
                          fMicro_, fState_, fPct_, fModalTitle_, fModalBody_, fLogo_;

    TextField folder_;
    Dropdown  version_;

    RectF titleBar_, logoRect_, minRect_, closeRect_;
    RectF statusPanel_, statusMicro_, statusWord_, statusLine_, statusPct_, waveRect_,
          meterRect_;
    RectF labelFolder_, folderRect_, browseRect_, labelVersion_, versionRect_, runRect_;
    RectF modalPanel_, modalPrimary_, modalCloseRect_;

    enum class Stage { Ready, Running, Success, Error };
    Stage stage_ = Stage::Ready;
    std::wstring stageText_ = L"READY";
    bool running_ = false;
    bool detected_ = false;
    bool folderValid_ = false;
    std::vector<std::string> versions_;
    std::map<std::string, VersionInfo> versionData_;
    int versionIndex_ = -1;
    // The build list is the only network dependency in the app; keep its
    // failure visible and retry it instead of showing "fetching" forever.
    bool versionsLoading_ = false;
    bool versionsFailed_ = false;
    int  versionsAttempts_ = 0;
    float versionsRetryAt_ = -1.0f;
    int focusIndex_ = -1;
    bool keyboardFocus_ = false;

    int progress_ = 0;
    gfx::Anim progressShown_{0.0f, 0.0f, 7.0f};
    gfx::Anim browseHover_{0.0f, 0.0f, 16.0f};
    gfx::Anim runHover_{0.0f, 0.0f, 16.0f};
    gfx::Anim minHover_{0.0f, 0.0f, 18.0f};
    gfx::Anim closeHover_{0.0f, 0.0f, 18.0f};
    gfx::Anim browsePress_{0.0f, 0.0f, 24.0f};
    gfx::Anim runPress_{0.0f, 0.0f, 24.0f};
    gfx::Spring runSpring_{1.0f};
    gfx::Spring modalSpring_{0.0f};
    int pressed_ = 0;  // 0 none, 1 browse, 2 run, 3 min, 4 close

    gfx::Anim stateAnim_{1.0f, 1.0f, 16.0f};
    gfx::Anim lineAnim_{1.0f, 1.0f, 20.0f};
    std::wstring stateKey_, lineKey_;
    float kick_ = 0.0f;
    // Waveform morph. One-hot mode weights (idle, scanning, running, success,
    // failure) ease toward the current state, and the harmonic phases are
    // integrated at the blended rate. Blending in parameter space this way
    // lets a state change bend the existing trace into the next one instead
    // of swapping formulas and popping the whole shape.
    float waveW_[5] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    float wavePh1_ = 0.0f, wavePh2_ = 0.0f, wavePh3_ = 0.0f;
    float modalDelay_ = -1.0f;

    bool modalOpen_ = false;
    bool modalClosing_ = false;
    bool modalSuccess_ = true;
    bool modalWarn_ = false;
    std::wstring modalTitle_, modalDetail_, modalPath_;
    gfx::Anim modalAnim_{0.0f, 0.0f, 16.0f};
    // Faster internal staging clock than a full sheet: the card lands, then
    // its seal, copy and action resolve inside roughly half a second.
    gfx::Anim modalReveal_{0.0f, 0.0f, 7.0f};
    gfx::Anim modalPrimaryHover_{0.0f, 0.0f, 16.0f};
    gfx::Anim modalCloseHover_{0.0f, 0.0f, 18.0f};
    float modalLinger_ = -1.0f;  // seconds left before auto-dismiss, -1 = held
    bool modalHovered_ = false;
    int modalPressed_ = 0;  // 1 action, 0 none

    // Custom folder picker: a panel that unfolds from the Browse button.
    struct PickerEntry {
        std::wstring name;
        fs::path path;
        bool up = false;
        bool drive = false;
    };
    struct PickerListPayload {
        int generation = 0;
        bool drives = false;
        bool error = false;  // folder exists but could not be read
        fs::path dir;
        std::vector<PickerEntry> entries;
    };
    // Recently visited folders, most recent first. Revisiting a folder then
    // paints synchronously instead of starting another worker and flashing
    // the loading state. Huge folders are not cached to keep the copy cheap.
    struct PickerCacheEntry {
        std::wstring dir;
        std::vector<PickerEntry> entries;
        bool error = false;
    };
    static constexpr size_t kPickerCacheMax = 6;
    static constexpr size_t kPickerCacheEntriesMax = 3000;
    static void EnumerateDirs(const fs::path& dir, std::vector<PickerEntry>& out,
                              const std::atomic<int>* guard = nullptr, int expected = 0,
                              bool* errorOut = nullptr);
    static void EnumerateDrives(std::vector<PickerEntry>& out);
    void PickerCachePut(const std::wstring& dir, const std::vector<PickerEntry>& entries,
                        bool error);
    const PickerCacheEntry* PickerCacheFind(const std::wstring& dir) const;
    void UpdatePickerPointer(POINT p);
    bool pickerOpen_ = false;
    bool pickerAtDrives_ = false;
    bool pickerClosing_ = false;
    // 0 = just opened / fully closed, 1 = at rest. Advanced by time so the
    // panel's entrance has a fixed, even cadence instead of a spring tail.
    float pickerT_ = 1.0f;
    bool pickerLoading_ = false;
    bool pickerLoadError_ = false;
    float pickerLoadAge_ = 0.0f;
    int pickerLoadGen_ = 0;
    // Shared with workers so a navigation that is already obsolete stops
    // walking a huge folder instead of competing with the new one.
    std::shared_ptr<std::atomic<int>> pickerGenGuard_ =
        std::make_shared<std::atomic<int>>(0);
    std::wstring pickerDir_;
    std::vector<PickerEntry> pickerEntries_;
    std::vector<PickerCacheEntry> pickerCache_;
    int pickerSel_ = -1;
    int pickerHover_ = -1;
    // Type-ahead: letters typed in the picker jump to the first matching
    // folder, exactly like Explorer. Short-lived so it never blocks navigation.
    std::wstring pickerType_;
    float pickerTypeAt_ = -1.0f;
    int pickerPressed_ = 0;  // 1 close, 2 up, 3 use, 4 cancel
    float pickerAge_ = 0.0f;  // seconds since the panel opened
    bool pickerScrollDrag_ = false;
    float pickerScrollGrab_ = 0.0f;
    float pickerScroll_ = 0.0f, pickerScrollTarget_ = 0.0f;
    gfx::Anim pickerCloseHover_{0.0f, 0.0f, 16.0f};
    gfx::Anim pickerUpHover_{0.0f, 0.0f, 16.0f};
    gfx::Anim pickerUseHover_{0.0f, 0.0f, 16.0f};
    gfx::Anim pickerCancelHover_{0.0f, 0.0f, 16.0f};
    RectF pickerPanel_, pickerPathRect_, pickerUpRect_, pickerCloseRect_, pickerListRect_,
          pickerUseRect_, pickerCancelRect_;
    float pickerRowH_ = 36.0f;

    // Startup intro: a short, deliberate load that expands into the app.
    bool intro_ = true;
    bool introRevealing_ = false;
    float introOffset_ = 0.0f;
    bool introFolderDone_ = false;
    bool introVersionsDone_ = false;
    bool introWarmDone_ = false;
    bool warmStarted_ = false;
    bool versionsStarted_ = false;
    float introProgress_ = 0.0f;
    // The detected folder is enumerated once, before the picker is opened.
    bool pickerWarmReady_ = false;
    bool pickerWarmError_ = false;
    fs::path pickerWarmDir_;
    std::vector<PickerEntry> pickerWarmEntries_;

    HDC memDC_ = nullptr;
    HBITMAP memBmp_ = nullptr;
    void* memBits_ = nullptr;
    int bmpW_ = 0, bmpH_ = 0;

    // The canvas is static, so it is painted once into its own DIB (gradient,
    // edge) and blitted each frame instead of being redrawn.
    HDC bgDC_ = nullptr;
    HBITMAP bgBmp_ = nullptr;
    int bgW_ = 0, bgH_ = 0;

    // A still copy of the last full frame. While only the instrument's trace
    // and meter are moving, the chrome is restored from this instead of being
    // re-rendered: text shaping and the panel gradients are the expensive part
    // of a frame, and they cannot change while the app is at rest.
    HDC stillDC_ = nullptr;
    HBITMAP stillBmp_ = nullptr;
    int stillW_ = 0, stillH_ = 0;
    bool stillValid_ = false;
    bool wasRealAnim_ = false;
    bool fullFrame_ = true;
    bool folderDirty_ = false;
    bool caretWasOn_ = false;

    std::chrono::steady_clock::time_point lastTick_{};
    // True while something other than the always-on idle wave is moving. The
    // loop uses it to choose the vblank-locked 144 Hz path or the calm timer.
    bool realAnim_ = false;
};

// ── lifecycle ────────────────────────────────────────────────────────────────

bool App::Create() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kClass;
    // Load the correct-size frame from the multi-resolution icon rather than
    // letting the system scale one bitmap for both the taskbar and small views.
    wc.hIcon = (HICON)LoadImageW(inst_, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                 GetSystemMetrics(SM_CXICON),
                                 GetSystemMetrics(SM_CYICON), 0);
    if (!wc.hIcon) wc.hIcon = LoadIconW(inst_, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(inst_, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), 0);
    if (!wc.hIconSm) wc.hIconSm = wc.hIcon;
    if (!RegisterClassExW(&wc)) return false;

    UINT sysDpi = 96;
    using GetDpiForSystemFn = UINT(WINAPI*)();
    if (auto fn = (GetDpiForSystemFn)GetProcAddress(GetModuleHandleW(L"user32.dll"),
                                                    "GetDpiForSystem"))
        sysDpi = fn();
    else {
        HDC dc = GetDC(nullptr);
        sysDpi = (UINT)GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(nullptr, dc);
    }
    scale_ = (float)sysDpi / 96.0f;

    int w = (int)std::lround(800.0f * scale_);
    int h = (int)std::lround(500.0f * scale_);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;

    hwnd_ = CreateWindowExW(0, kClass, kTitle,
                            WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_SYSMENU,
                            x, y, w, h, nullptr, nullptr, inst_, this);
    if (!hwnd_) return false;

    // A folder dragged onto the window becomes the target, matching the
    // familiar installer gesture.
    DragAcceptFiles(hwnd_, TRUE);

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    int corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    MARGINS margins{1, 1, 1, 1};
    DwmExtendFrameIntoClientArea(hwnd_, &margins);

    RebuildFonts();
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    width_ = (float)rc.right;
    height_ = (float)rc.bottom;
    Layout();

    folder_.SetPlaceholder(L"Choose your Geometry Dash folder");
    folder_.SetIcon(gfx::Icon::Folder);
    folder_.SetPathMode(true);
    folder_.onChange = [this] {
        folderValid_ = FolderIsValid();
        folderDirty_ = true;
        pickerWarmReady_ = false;
        pickerWarmError_ = false;
        pickerWarmEntries_.clear();
        if (stage_ == Stage::Success || stage_ == Stage::Error) {
            stage_ = Stage::Ready;
            stageText_ = L"READY";
            progress_ = 0;
            progressShown_.Set(0.0f);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    };
    folder_.onSubmit = [this] { StartRun(); };

    version_.onSelect = [this](int idx) {
        versionIndex_ = idx;
        if (stage_ == Stage::Success || stage_ == Stage::Error) {
            stage_ = Stage::Ready;
            stageText_ = L"READY";
            progress_ = 0;
            progressShown_.Set(0.0f);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    };

    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    lastTick_ = std::chrono::steady_clock::now();

    HWND hwnd = hwnd_;
    // Folder detection starts immediately; the build fetch is kicked off a
    // little later by the intro so the loading screen stays fluid.
    std::thread([hwnd] {
        fs::path f = FindGdFolder();
        if (IsWindow(hwnd))
            PostMessageW(hwnd, WM_APP_FOLDER, 0, (LPARAM) new std::wstring(f.wstring()));
    }).detach();

    return true;
}

int App::Run() {
    // Two clocks.
    //
    // While something is really moving, frames are built *behind* the
    // compositor's refresh: DwmFlush() returns at the vertical blank, the frame
    // is then ticked and painted with a whole refresh interval to spare, and it
    // reaches the screen at the next refresh. Waiting on a timer before
    // painting instead put the paint at an arbitrary phase, where it regularly
    // landed on the wrong side of the next blank and slipped a whole refresh;
    // motion then advanced in 7/14 ms steps that read as 70 fps stutter on a
    // 144 Hz panel.
    //
    // While only the instrument's slow idle wave is moving there is no reason
    // to wake that pipeline 144 times a second, so the loop waits on a
    // waitable timer at 20 ms. Any message wakes it immediately, and any real
    // animation takes the fast path on the same frame.
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr,
                                          CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);

    if (!timer) {
        // Extremely unlikely fallback.
        SetTimer(hwnd_, 1, 6, nullptr);
        MSG fallback{};
        while (GetMessageW(&fallback, nullptr, 0, 0)) {
            TranslateMessage(&fallback);
            DispatchMessageW(&fallback);
        }
        return (int)fallback.wParam;
    }

    // The idle wave is deliberately slow, so it does not need 144 updates a
    // second. 30 fps keeps it fluid while halving the paint work compared with
    // the old 50 fps idle tick; real motion still takes the vblank-locked path.
    // When the window is not active there is nothing on screen that changes
    // except scheduled UI (toast linger, build retries), so the clock relaxes
    // to 10 Hz and the process sleeps instead of waking 50 times a second.
    LARGE_INTEGER due;
    due.QuadPart = -330000LL;
    DWORD idleMs = 33;
    SetWaitableTimer(timer, &due, idleMs, nullptr, nullptr, FALSE);
    lastTick_ = std::chrono::steady_clock::now();

    MSG msg{};
    bool quit = false;
    bool anim = true;  // the intro is live from the first frame
    bool pendingPaint = false;

    while (!quit) {
        const DWORD wantIdleMs = active_ ? 33 : 100;
        if (wantIdleMs != idleMs) {
            idleMs = wantIdleMs;
            due.QuadPart = -(LONGLONG)idleMs * 10000LL;
            SetWaitableTimer(timer, &due, idleMs, nullptr, nullptr, FALSE);
        }

        // Full-rate motion is worth the vblank pipeline only while the window
        // is actually being watched; a background toast slide or state morph
        // runs on the calm timer instead.
        if (anim && active_) {
            DwmFlush();
        } else {
            DWORD wait = MsgWaitForMultipleObjectsEx(1, &timer, INFINITE, QS_ALLINPUT,
                                                     MWMO_INPUTAVAILABLE);
            if (wait != WAIT_OBJECT_0 && wait != WAIT_OBJECT_0 + 1) break;
        }

        // Drain the queue at frame cadence. WM_PAINT is swallowed here and the
        // update region validated, because Frame paints the whole window in one
        // pass: dispatching it too would double the per-frame render cost and
        // start missing refreshes. Leaving the region set is worse still -- a
        // synthesized WM_PAINT would be produced on every drain, starving the
        // frame clock entirely. The request is remembered so it still paints
        // even when nothing else is moving.
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quit = true;
                break;
            }
            if (msg.message == WM_PAINT) {
                ValidateRect(hwnd_, nullptr);
                pendingPaint = true;
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (quit) break;

        anim = Frame(pendingPaint);
        pendingPaint = false;
    }

    CancelWaitableTimer(timer);
    CloseHandle(timer);
    return (int)msg.wParam;
}

bool App::Frame(bool forcePaint) {
    auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - lastTick_).count();
    lastTick_ = now;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.05f) dt = 0.05f;

    if (IsIconic(hwnd_)) {
        realAnim_ = false;
        return false;
    }

    bool painted = Tick(dt) || forcePaint;
    if (painted) {
        InvalidateRect(hwnd_, nullptr, FALSE);
        UpdateWindow(hwnd_);
    }
    return realAnim_;
}

void App::RebuildFonts() {
    fSub_        = gfx::MakeFont(S(13.5f));
    fLabel_      = gfx::MakeFont(S(12.0f));
    fButton_     = gfx::MakeFont(S(13.5f), FontStyleBold);
    fSmall_      = gfx::MakeFont(S(12.0f));
    fMono_       = gfx::MakeFont(S(10.5f), FontStyleRegular, true);
    fDetail_     = gfx::MakeFont(S(12.5f));
    fMicro_      = gfx::MakeFont(S(10.0f), FontStyleRegular, true);
    fState_      = gfx::MakeDisplayFont(S(30.0f), FontStyleBold);
    fPct_        = gfx::MakeDisplayFont(S(38.0f), FontStyleRegular);
    fModalTitle_ = gfx::MakeDisplayFont(S(19.0f), FontStyleBold);
    fModalBody_  = gfx::MakeFont(S(12.5f));
    fLogo_       = gfx::MakeDisplayFont(S(13.5f), FontStyleBold);
}

void App::Layout() {
    const float s = scale_;
    const float W = width_, H = height_;
    const float margin = 52.0f * s;
    const float cw = std::min(W - 2.0f * margin, 696.0f * s);
    const float cx = (W - cw) * 0.5f;
    const float top = std::max(0.0f, (H - 500.0f * s) * 0.5f);

    titleBar_ = RectF(0, 0, W, 48.0f * s);
    logoRect_ = RectF(cx, 17.0f * s, 3.0f * s, 14.0f * s);
    closeRect_ = RectF(W - 18.0f * s - 30.0f * s, 9.0f * s, 30.0f * s, 30.0f * s);
    minRect_ = RectF(closeRect_.X - 34.0f * s, 9.0f * s, 30.0f * s, 30.0f * s);

    // The signal instrument is the hero: one live surface for every state.
    statusPanel_ = RectF(cx, top + 64.0f * s, cw, 212.0f * s);
    const float ins = 24.0f * s;
    statusMicro_ = RectF(cx + ins, statusPanel_.Y + 18.0f * s, cw - ins * 2.0f, 14.0f * s);
    statusPct_ = RectF(cx + cw - ins - 140.0f * s, statusPanel_.Y + 36.0f * s,
                       140.0f * s, 50.0f * s);
    statusWord_ = RectF(cx + ins, statusPanel_.Y + 42.0f * s,
                        cw - ins * 2.0f - 156.0f * s, 42.0f * s);
    statusLine_ = RectF(cx + ins, statusPanel_.Y + 88.0f * s,
                        cw - ins * 2.0f, 20.0f * s);
    waveRect_ = RectF(cx + ins, statusPanel_.Y + 116.0f * s,
                      cw - ins * 2.0f, 62.0f * s);
    meterRect_ = RectF(cx + ins, statusPanel_.Y + 188.0f * s,
                       cw - ins * 2.0f, 8.0f * s);

    labelFolder_ = RectF(cx, top + 302.0f * s, cw, 14.0f * s);
    const float browseW = 104.0f * s;
    const float gap = 10.0f * s;
    folderRect_ = RectF(cx, top + 320.0f * s, cw - browseW - gap, 46.0f * s);
    browseRect_ = RectF(cx + cw - browseW, top + 320.0f * s, browseW, 46.0f * s);

    labelVersion_ = RectF(cx, top + 382.0f * s, cw, 14.0f * s);
    const float runW = 184.0f * s;
    versionRect_ = RectF(cx, top + 400.0f * s, cw - runW - gap, 46.0f * s);
    runRect_ = RectF(cx + cw - runW, top + 400.0f * s, runW, 46.0f * s);

    folder_.Layout(folderRect_, s);
    version_.Layout(versionRect_, s);
    LayoutPicker();
    LayoutModal();
}

void App::LayoutModal() {
    const float s = scale_;
    const float pad = 16.0f * s;
    const float w = 300.0f * s;
    const float h = 104.0f * s;
    // Result notifications dock to the top-right of the content column, like a
    // system toast, instead of covering the whole window.
    const float right = std::min(width_ - 52.0f * s, (width_ + 696.0f * s) * 0.5f);
    modalPanel_ = RectF(right - w, 56.0f * s, w, h);

    const float cs = 18.0f * s;
    modalCloseRect_ = RectF(modalPanel_.GetRight() - pad - cs,
                            modalPanel_.Y + pad - 3.0f * s, cs, cs);

    const float bw = 124.0f * s, bh = 26.0f * s;
    modalPrimary_ = RectF(modalPanel_.GetRight() - pad - bw,
                          modalPanel_.GetBottom() - pad - bh, bw, bh);
}

void App::EnsureBackbuffer(int w, int h) {
    if (memBmp_ && bmpW_ == w && bmpH_ == h) return;
    if (memBmp_) { DeleteObject(memBmp_); memBmp_ = nullptr; }
    if (memDC_) { DeleteDC(memDC_); memDC_ = nullptr; }
    HDC screen = GetDC(hwnd_);
    memDC_ = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    memBmp_ = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &memBits_, nullptr, 0);
    ReleaseDC(hwnd_, screen);
    if (memBmp_) SelectObject(memDC_, memBmp_);
    bmpW_ = w;
    bmpH_ = h;
}

void App::EnsureBackground(int w, int h) {
    if (bgBmp_ && bgW_ == w && bgH_ == h) return;
    if (bgBmp_) { DeleteObject(bgBmp_); bgBmp_ = nullptr; }
    if (bgDC_) { DeleteDC(bgDC_); bgDC_ = nullptr; }

    HDC screen = GetDC(hwnd_);
    bgDC_ = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    bgBmp_ = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(hwnd_, screen);
    bgW_ = w;
    bgH_ = h;
    if (!bgBmp_) return;
    SelectObject(bgDC_, bgBmp_);

    PaintBackground(bgDC_);
}

void App::EnsureStill(int w, int h) {
    if (stillBmp_ && stillW_ == w && stillH_ == h) return;
    if (stillBmp_) { DeleteObject(stillBmp_); stillBmp_ = nullptr; }
    if (stillDC_) { DeleteDC(stillDC_); stillDC_ = nullptr; }
    stillValid_ = false;

    HDC screen = GetDC(hwnd_);
    stillDC_ = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    stillBmp_ = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(hwnd_, screen);
    stillW_ = w;
    stillH_ = h;
    if (stillBmp_) SelectObject(stillDC_, stillBmp_);
}

// ── frame ────────────────────────────────────────────────────────────────────

UiContext App::MakeContext(float dt) const {
    UiContext c;
    c.hwnd = hwnd_;
    c.dpi = scale_;
    c.dt = dt;
    GetCursorPos(&c.mouse);
    ScreenToClient(hwnd_, &c.mouse);
    c.lbutton = (GetKeyState(VK_LBUTTON) & 0x8000) != 0;
    c.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    c.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    c.client = {rc.right, rc.bottom};
    return c;
}

float App::Ease(float delay, float dur) const {
    // The menu's staggered entrance starts when the intro hands over, not at
    // process start, so the reveal carries the same choreography.
    return gfx::EaseOutQuint(gfx::Clamp01((t_ - introOffset_ - delay) / dur));
}

bool App::Tick(float dt) {
    t_ += dt;

    // ── waveform mode morph ──────────────────────────────────────────────────
    {
        const int mode = running_ ? 2
                       : stage_ == Stage::Success ? 3
                       : stage_ == Stage::Error ? 4
                       : !detected_ ? 1 : 0;
        // Same easing factor for every weight keeps the set summing to one,
        // so the blended parameters stay within the real configurations.
        const float f = 1.0f - std::exp(-9.0f * dt);
        for (int i = 0; i < 5; ++i)
            waveW_[i] += ((i == mode ? 1.0f : 0.0f) - waveW_[i]) * f;
        // Frequency is blended before integration, so a state change alters
        // the rate of travel but never discontinuously shifts the phase.
        const float w1 = waveW_[0] * 0.95f + waveW_[1] * 2.8f + waveW_[2] * 2.4f +
                         waveW_[3] * 1.2f + waveW_[4] * 4.6f;
        const float w2 = waveW_[0] * 1.55f + waveW_[1] * 4.4f + waveW_[2] * 3.8f +
                         waveW_[3] * 1.9f + waveW_[4] * 9.0f;
        const float w3 = waveW_[0] * 2.5f + waveW_[1] * 6.2f + waveW_[2] * 5.6f +
                         waveW_[3] * 2.8f + waveW_[4] * 12.0f;
        wavePh1_ += w1 * dt;
        wavePh2_ += w2 * dt;
        wavePh3_ += w3 * dt;
    }

    // ── startup intro ────────────────────────────────────────────────────────
    if (!versionsStarted_ && t_ >= 0.16f) StartVersionsFetch();
    // A failed fetch retries quietly in the background: 3s, 6s, then every 12s.
    // The build field and status line make the failure visible in the meantime.
    if (versionsFailed_ && !versionsLoading_ && versionsRetryAt_ >= 0.0f &&
        t_ >= versionsRetryAt_)
        StartVersionsFetch(true);
    if (intro_) {
        // Purely time-predicted handoff: the loading screen always ends on
        // schedule. Slow work continues in the background and fills into the
        // menu, which is already interactive.
        if (!introRevealing_ && t_ >= kIntroRevealAt) {
            introRevealing_ = true;
            introOffset_ = t_;
            // The instrument gets a fresh word entrance as the menu takes over.
            stateAnim_.Set(0.0f);
            lineAnim_.Set(0.0f);
            kick_ = 1.0f;
        }
        if (introRevealing_ && IntroReveal() >= 1.0f) {
            intro_ = false;
            introRevealing_ = false;
        }

        // The scale follows the same predicted clock, so it reaches 100%
        // exactly at the handoff instead of stalling on a slow request.
        const float countSpan = std::max(0.25f, kIntroRevealAt - 0.10f);
        float predicted = gfx::Clamp01(t_ / countSpan);
        predicted = predicted * predicted * (3.0f - 2.0f * predicted);
        float target = 0.03f + 0.97f * predicted;
        if (introRevealing_) target = 1.0f;
        const float progSpeed = introRevealing_ ? 16.0f : 9.0f;
        introProgress_ +=
            (target - introProgress_) * (1.0f - std::exp(-progSpeed * dt));
    }

    UiContext ctx = MakeContext(dt);

    UiContext fieldCtx = ctx;
    // An open menu, picker or sheet owns the pointer; the path field behind it
    // must not keep reacting to hover as if it were still clickable.
    if (version_.IsOpen() || pickerOpen_)
        fieldCtx.mouse = POINT{-100000, -100000};
    folder_.Update(fieldCtx);
    version_.Update(ctx);

    {
        std::wstring p = Trim(folder_.Text());
        folder_.SetPathState(p.empty() ? TextField::PathState::None
                                       : (folderValid_ ? TextField::PathState::Valid
                                                       : TextField::PathState::Invalid));
    }

    bool inBrowse = InRect(browseRect_, ctx.mouse);
    bool inRun = InRect(runRect_, ctx.mouse);
    browseHover_.target = inBrowse ? 1.0f : 0.0f;
    runHover_.target = inRun ? 1.0f : 0.0f;
    minHover_.target = InRect(minRect_, ctx.mouse) ? 1.0f : 0.0f;
    closeHover_.target = InRect(closeRect_, ctx.mouse) ? 1.0f : 0.0f;
    browsePress_.target = (pressed_ == 1 && inBrowse) ? 1.0f : 0.0f;
    runPress_.target = (pressed_ == 2 && inRun) ? 1.0f : 0.0f;
    browseHover_.Update(dt);
    runHover_.Update(dt);
    minHover_.Update(dt);
    closeHover_.Update(dt);
    browsePress_.Update(dt);
    runPress_.Update(dt);

    runSpring_.target = running_ ? 1.0f
                                 : 1.0f + runHover_.value * 0.012f - runPress_.value * 0.024f;
    runSpring_.Update(dt);

    progressShown_.target = (float)progress_;
    progressShown_.Update(dt);

    // Every meaningful change gives the instrument a small impulse.
    std::wstring word = StateWord();
    if (word != stateKey_) {
        stateKey_ = word;
        stateAnim_.Set(0.0f);
        kick_ = 1.0f;
    }
    stateAnim_.target = 1.0f;
    stateAnim_.Update(dt);

    std::wstring line = StateLine();
    if (line != lineKey_) {
        lineKey_ = line;
        lineAnim_.Set(0.0f);
        kick_ = std::max(kick_, 0.45f);
    }
    lineAnim_.target = 1.0f;
    lineAnim_.Update(dt);
    kick_ = std::max(0.0f, kick_ - dt * 1.7f);

    if (modalDelay_ >= 0.0f) {
        modalDelay_ -= dt;
        if (modalDelay_ <= 0.0f) {
            modalDelay_ = -1.0f;
            modalOpen_ = true;
            modalClosing_ = false;
            modalAnim_.Set(0.0f);
            modalSpring_.Set(0.0f);
            modalReveal_.Set(0.0f);
            modalLinger_ = kToastLinger;
            modalAnim_.target = 1.0f;
        }
    }
    modalAnim_.target = (modalOpen_ && !modalClosing_) ? 1.0f : 0.0f;
    modalAnim_.Update(dt);
    modalReveal_.target = (modalOpen_ && !modalClosing_) ? 1.0f : 0.0f;
    modalReveal_.Update(dt);
    modalSpring_.target = (modalOpen_ && !modalClosing_) ? 1.0f : 0.0f;
    modalSpring_.Update(dt);
    if (modalClosing_ && modalAnim_.value <= 0.02f) {
        modalClosing_ = false;
        modalOpen_ = false;
        modalAnim_.Set(0.0f);
    }

    modalHovered_ = modalOpen_ && !modalClosing_ && InRect(modalPanel_, ctx.mouse);
    modalPrimaryHover_.target =
        (modalOpen_ && !modalClosing_ && InRect(modalPrimary_, ctx.mouse)) ? 1.0f : 0.0f;
    modalCloseHover_.target =
        (modalOpen_ && !modalClosing_ && InRect(modalCloseRect_, ctx.mouse)) ? 1.0f : 0.0f;
    modalPrimaryHover_.Update(dt);
    modalCloseHover_.Update(dt);

    // Notifications retire themselves, but linger while the pointer is on the
    // card so the action never disappears mid-click.
    if (modalOpen_ && !modalClosing_ && modalLinger_ > 0.0f && !modalHovered_) {
        modalLinger_ -= dt;
        if (modalLinger_ <= 0.0f) CloseModal();
    }

    if (pickerOpen_) {
        pickerAge_ += dt;
        if (pickerLoading_) pickerLoadAge_ += dt;

        // The sheet rises into place on a fixed clock. Interacting is never
        // gated on this: the pointer, keys and rows stay live from frame one,
        // and a click that lands during the entrance is honoured.
        if (pickerClosing_) {
            pickerT_ -= dt / kPickerCloseDur;
            if (pickerT_ <= 0.0f) {
                pickerT_ = 0.0f;
                pickerClosing_ = false;
                pickerOpen_ = false;
                // The listing is only needed while the sheet is up. Reopening
                // is served by the small recent-folder cache, so dropping this
                // copy releases the enumerated names instead of keeping them
                // resident for the rest of the session.
                pickerEntries_.clear();
                pickerEntries_.shrink_to_fit();
            }
        } else {
            pickerT_ = std::min(1.0f, pickerT_ + dt / kPickerOpenDur);
        }

        if (!pickerClosing_) UpdatePickerPointer(ctx.mouse);
        pickerCloseHover_.Update(dt);
        pickerUpHover_.Update(dt);
        pickerUseHover_.Update(dt);
        pickerCancelHover_.Update(dt);

        float maxScroll = std::max(0.0f, (float)pickerEntries_.size() * pickerRowH_ -
                                            pickerListRect_.Height);
        pickerScrollTarget_ = std::max(0.0f, std::min(pickerScrollTarget_, maxScroll));
        pickerScroll_ += (pickerScrollTarget_ - pickerScroll_) *
                         std::min(1.0f, dt * 30.0f);
    }

    bool anim = t_ < 2.0f || intro_ || running_ ||
                !progressShown_.Settled() ||
                folder_.Animating() || version_.Animating() ||
                !browseHover_.Settled() || !runHover_.Settled() ||
                !minHover_.Settled() || !closeHover_.Settled() ||
                !browsePress_.Settled() || !runPress_.Settled() ||
                !runSpring_.Settled() || !modalSpring_.Settled() ||
                !modalAnim_.Settled() || !modalReveal_.Settled() ||
                !modalPrimaryHover_.Settled() ||
                !modalCloseHover_.Settled() || modalDelay_ >= 0.0f ||
                (pickerOpen_ && (pickerClosing_ || pickerT_ < 1.0f)) ||
                std::fabs(pickerScrollTarget_ - pickerScroll_) > 0.05f ||
                pickerScrollDrag_ ||
                !pickerCloseHover_.Settled() || !pickerUpHover_.Settled() ||
                !pickerUseHover_.Settled() || !pickerCancelHover_.Settled() ||
                !stateAnim_.Settled() || !lineAnim_.Settled() || kick_ > 0.0f;
    // "Real" motion gets the vblank-locked full-rate path.
    realAnim_ = anim;

    // The folder spinner and the always-on idle wave only need the calm clock.
    // They still repaint, they just do not wake the compositor 144 times a
    // second. Keeping them out of realAnim_ is what stops an open picker from
    // pinning the process at full rate after it has finished loading.
    if (pickerLoading_) anim = true;
    const bool pickerResting =
        pickerOpen_ && !pickerClosing_ && pickerT_ >= 1.0f && !pickerLoading_;
    // An open build menu is opaque enough that the wave behind it can rest too.
    const bool menuResting = version_.IsOpen() && !versionsLoading_;
    // The instrument keeps breathing while the window is in use. Behind the
    // picker's scrim it is effectively frozen, so a resting picker draws only
    // when the pointer or a key actually asks for a new frame.
    if (active_ && !IsIconic(hwnd_) && !pickerResting && !menuResting) anim = true;
    // The build list's loading dots still pulse while the menu is open.
    if (version_.IsOpen() && versionsLoading_) anim = true;

    // Settle the last sub-pixel of a motion with one full frame, so the still
    // cache is not frozen a hair before the animation actually ended.
    if (wasRealAnim_ && !realAnim_) fullFrame_ = true;
    wasRealAnim_ = realAnim_;
    return anim;
}

void App::Render(HDC target) {
    EnsureBackbuffer((int)width_, (int)height_);
    EnsureBackground((int)width_, (int)height_);
    EnsureStill((int)width_, (int)height_);

    // At rest only the trace and the meter shimmer move. Restore that slice of
    // the last full frame and redraw just the signal, instead of reshaping all
    // of the text and panel chrome on every idle tick.
    const bool stillFrame =
        stillValid_ && !realAnim_ && !fullFrame_ && !intro_ && detected_ &&
        !running_ && !version_.IsOpen() &&
        !pickerOpen_ && !modalOpen_ && modalDelay_ < 0.0f;
    if (stillFrame && stillDC_) {
        const float s = scale_;
        int sx = (int)std::floor(waveRect_.X - 12.0f * s);
        int sy = (int)std::floor(waveRect_.Y - 12.0f * s);
        int ex = (int)std::ceil(waveRect_.GetRight() + 12.0f * s);
        int ey = (int)std::ceil(meterRect_.GetBottom() + 12.0f * s);
        sx = std::max(0, sx);
        sy = std::max(0, sy);
        ex = std::min((int)width_, ex);
        ey = std::min((int)height_, ey);
        if (ex > sx && ey > sy) {
            BitBlt(memDC_, sx, sy, ex - sx, ey - sy, stillDC_, sx, sy, SRCCOPY);
            Graphics g(memDC_);
            gfx::SetSmooth(g);
            GraphicsState st = g.Save();
            g.SetClip(RectF((float)sx, (float)sy, (float)(ex - sx), (float)(ey - sy)),
                      CombineModeIntersect);
            PaintSignalTrace(g, 1.0f);
            g.Restore(st);

            // A focused path field still blinks its caret and accepts edits, so
            // repaint just that field when the caret toggles or input changed.
            // One field is cheap; repainting the whole form for a caret is not.
            bool needField = false;
            if (folder_.Focused()) {
                const bool caretOn = folder_.CaretOn();
                needField = folderDirty_ || caretOn != caretWasOn_ ||
                            (GetKeyState(VK_LBUTTON) & 0x8000) != 0;
                caretWasOn_ = caretOn;
            } else {
                caretWasOn_ = false;
            }
            folderDirty_ = false;
            if (needField) {
                int fx = (int)std::floor(folderRect_.X - 4.0f * s);
                int fy = (int)std::floor(folderRect_.Y - 4.0f * s);
                int fex = (int)std::ceil(folderRect_.GetRight() + 4.0f * s);
                int fey = (int)std::ceil(folderRect_.GetBottom() + 4.0f * s);
                fx = std::max(0, fx);
                fy = std::max(0, fy);
                fex = std::min((int)width_, fex);
                fey = std::min((int)height_, fey);
                if (fex > fx && fey > fy) {
                    BitBlt(memDC_, fx, fy, fex - fx, fey - fy, stillDC_, fx, fy, SRCCOPY);
                    GraphicsState fs = g.Save();
                    g.SetClip(RectF((float)fx, (float)fy, (float)(fex - fx),
                                    (float)(fey - fy)),
                              CombineModeIntersect);
                    UiContext fctx = MakeContext(0.0f);
                    fctx.alpha = 1.0f;
                    folder_.Paint(g, fctx);
                    g.Restore(fs);
                }
            }
        }
        BitBlt(target, 0, 0, (int)width_, (int)height_, memDC_, 0, 0, SRCCOPY);
        return;
    }

    // A single static gradient canvas: blit it, then paint the interface on top.
    if (bgDC_)
        BitBlt(memDC_, 0, 0, (int)width_, (int)height_, bgDC_, 0, 0, SRCCOPY);
    else
        PaintBackground(memDC_);

    UiContext ctx = MakeContext(1.0f / 60.0f);

    Graphics g(memDC_);
    gfx::SetSmooth(g);

    const float rv = IntroReveal();
    if (intro_) PaintIntro(g);

    const float statusA = Ease(0.08f, 0.55f);
    // The trace can only be deferred past the still-frame capture when the
    // entrance has settled and no overlay or menu covers the signal panel.
    const bool canDeferSignal =
        !intro_ && statusA >= 0.999f && !version_.IsOpen() && !pickerOpen_ &&
        !modalOpen_ && modalDelay_ < 0.0f;
    bool deferSignal = false;

    if (!intro_) {
        PaintTitleBar(g, Ease(0.0f, 0.40f));
        PaintStatus(g, statusA);
        PaintForm(g, ctx);
        if (!canDeferSignal) PaintSignalLayer(g, statusA);
        deferSignal = canDeferSignal;
    } else if (rv > 0.0f) {
        // The seal opens into the menu: a rounded aperture grows out of the
        // intro mark until it owns the whole window, with the title, signal
        // panel and form arriving inside it on their own stagger.
        const float s = scale_;
        const float er = gfx::EaseOutQuint(rv);
        // The frame leads the fade so the menu text never sits half-clipped
        // under a still-small aperture.
        const float eg = gfx::EaseOutQuint(gfx::Clamp01(rv * 1.55f));
        const float seedW = 176.0f * s, seedH = 176.0f * s;
        const float seedX = width_ * 0.5f - seedW * 0.5f;
        const float seedY = 166.0f * s - seedH * 0.5f;
        RectF aperture(gfx::Lerp(seedX, 0.0f, eg),
                       gfx::Lerp(seedY, 0.0f, eg),
                       gfx::Lerp(seedW, width_, eg),
                       gfx::Lerp(seedH, height_, eg));
        const float radius = gfx::Lerp(34.0f * s, 0.0f, eg);
        GraphicsPath ap;
        gfx::RoundPath(ap, aperture, radius);
        GraphicsState gs = g.Save();
        g.SetClip(&ap, CombineModeIntersect);
        PaintTitleBar(g, Ease(0.0f, 0.40f));
        PaintStatus(g, statusA);
        PaintForm(g, ctx);
        PaintSignalLayer(g, statusA);
        g.Restore(gs);
        PaintRevealWireframes(g, rv);
        if (er < 0.998f) {
            float rim = 1.0f - er;
            gfx::StrokeRound(g, aperture, radius,
                             gfx::Alpha(gfx::T.accent, (int)(72.0f * rim)), 1.0f);
            gfx::StrokeRound(g, aperture, radius,
                             gfx::Alpha(gfx::T.accent2, (int)(24.0f * rim)), 7.0f);
        }
    }

    ctx.alpha = 1.0f;
    version_.PaintOverlay(g, ctx);
    PaintPicker(g);
    PaintModal(g);

    // Capture the chrome *without* the animated trace, then draw the trace on
    // top. The still cache feeds the idle fast path, so it must not include the
    // previous waveform -- otherwise restoring it and drawing a new trace would
    // leave both traces visible at once.
    if (deferSignal && stillBmp_ && stillDC_) {
        BitBlt(stillDC_, 0, 0, (int)width_, (int)height_, memDC_, 0, 0, SRCCOPY);
        stillValid_ = true;
        PaintSignalLayer(g, 1.0f);
    } else {
        // With an overlay or the entrance still moving there is no clean still
        // frame to cache; the next settled frame will capture one.
        stillValid_ = false;
    }
    fullFrame_ = false;
    BitBlt(target, 0, 0, (int)width_, (int)height_, memDC_, 0, 0, SRCCOPY);
}

void App::PaintBackground(HDC dc) {
    const float s = scale_;
    const float W = width_, H = height_;
    Graphics g(dc);
    gfx::SetSmooth(g);

    // A shallow graphite gradient gives the flat canvas depth without turning
    // the window into a decorative backdrop.
    LinearGradientBrush bg(RectF(0, 0, W, H), gfx::G(gfx::T.bg1), gfx::G(gfx::T.bg0),
                           LinearGradientModeVertical);
    g.FillRectangle(&bg, RectF(0, 0, W, H));

    // Quiet outer edge so the borderless window keeps a crisp silhouette.
    gfx::StrokeRound(g, RectF(0.5f, 0.5f, W - 1, H - 1), 12.0f * s,
                     gfx::C(255, 255, 255, 12), 1.0f);
}

void App::PaintIntro(Graphics& g) {
    const float s = scale_;
    const float W = width_, H = height_;
    const float cx = W * 0.5f;
    const float cy = 166.0f * s;

    // Two handoff speeds: the dial/seal lingers so the aperture can grow out
    // of it, while the wordmark and scale clear first. They sit exactly where
    // the menu is about to appear, so holding them would double-expose the
    // loader over the form during the crossfade.
    float out = 1.0f;      // dial, seal, reticle, glow, scan
    float outText = 1.0f;  // wordmark and segmented scale
    float textLift = 0.0f;
    if (introRevealing_) {
        const float d = t_ - introOffset_;
        out = 1.0f - gfx::Clamp01(d / 0.30f);
        // Text clears with a fast, front-loaded decay so it is out of the way
        // within ~0.1 s while still leaving a smooth, lifted exit.
        const float tf = gfx::Clamp01(d / 0.13f);
        const float inv = 1.0f - tf;
        outText = inv * inv;
        textLift = tf * 12.0f * s;
    }
    if (out <= 0.002f && outText <= 0.002f) return;

    auto A = [&](gfx::Color c, float mul = 1.0f) {
        return gfx::Alpha(c, (int)std::lround(c.a * out * mul));
    };
    auto AT = [&](gfx::Color c, float mul = 1.0f) {
        return gfx::Alpha(c, (int)std::lround(c.a * outText * mul));
    };

    const float enter = gfx::EaseOutQuint(gfx::Clamp01(t_ / 0.42f));
    const float p = gfx::Clamp01(introProgress_);
    const float pulse = 0.5f + 0.5f * std::sin(t_ * 5.0f);

    // Brass bloom behind the dial.
    {
        const float gr = 208.0f * s;
        GraphicsPath glow;
        glow.AddEllipse(cx - gr, cy - gr, gr * 2.0f, gr * 2.0f);
        PathGradientBrush pgb(&glow);
        pgb.SetCenterColor(gfx::G(gfx::Alpha(gfx::T.accent, (int)(18.0f * out))));
        Gdiplus::Color edge[1] = {gfx::G(gfx::Alpha(gfx::T.accent, 0))};
        int count = 1;
        pgb.SetSurroundColors(edge, &count);
        g.FillPath(&pgb, &glow);
    }

    // A slow scan line keeps the canvas alive without adding noise.
    {
        const float scan = std::fmod(t_ * 0.5f, 1.0f);
        const float y = H * (0.10f + scan * 0.80f);
        SolidBrush ln(gfx::G(A(gfx::Alpha(gfx::T.accent, 9))));
        g.FillRectangle(&ln, RectF(0, y, W, 1.0f));
    }

    // Reticle: a hairline axis through the dial, drawn outward with capped ends.
    {
        const float grow = gfx::EaseOutQuint(gfx::Clamp01((t_ - 0.04f) / 0.52f));
        const float inner = 92.0f * s;
        const float outer = 206.0f * s;
        const float len = (outer - inner) * grow;
        if (len > 0.5f) {
            Pen axis(gfx::G(A(gfx::Alpha(gfx::T.border, 120), enter)), 1.0f);
            g.DrawLine(&axis, cx - inner - len, cy, cx - inner, cy);
            g.DrawLine(&axis, cx + inner, cy, cx + inner + len, cy);
            Pen cap(gfx::G(A(gfx::Alpha(gfx::T.borderHi, 150), enter * grow)), 1.0f);
            g.DrawLine(&cap, cx - inner - len, cy - 3.0f * s, cx - inner - len,
                       cy + 3.0f * s);
            g.DrawLine(&cap, cx + inner + len, cy - 3.0f * s, cx + inner + len,
                       cy + 3.0f * s);
        }
    }

    // The dial: a 60-tick ring whose brass sweep and head carry the boot
    // progress. It replaces a generic loading bar with an instrument reading.
    const float dialR = 66.0f * s;
    {
        Pen track(gfx::G(A(gfx::Alpha(gfx::T.border, 135), enter)), 1.0f);
        g.DrawEllipse(&track, cx - dialR, cy - dialR, dialR * 2.0f, dialR * 2.0f);

        const int ticks = 60;
        for (int i = 0; i < ticks; ++i) {
            const float frac = (float)i / (float)ticks;
            const bool lit = frac <= p + 0.0001f;
            const bool major = (i % 5) == 0;
            const float ang =
                (-90.0f + i * (360.0f / ticks)) * 3.14159265f / 180.0f;
            const float r0 = major ? 73.0f * s : 75.5f * s;
            const float r1 = 79.0f * s;
            Pen tick(gfx::G(A(lit ? gfx::Alpha(gfx::T.accent, major ? 210 : 140)
                                   : gfx::Alpha(gfx::T.borderHi, 80), enter)),
                     1.0f);
            g.DrawLine(&tick, cx + std::cos(ang) * r0, cy + std::sin(ang) * r0,
                       cx + std::cos(ang) * r1, cy + std::sin(ang) * r1);
        }

        if (p > 0.004f) {
            const float sweep = p * 360.0f;
            Pen arc(gfx::G(A(gfx::T.accent, 235)), 1.7f * s);
            arc.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            g.DrawArc(&arc, cx - dialR, cy - dialR, dialR * 2.0f, dialR * 2.0f,
                      -90.0f, sweep);
            const float a = (-90.0f + sweep) * 3.14159265f / 180.0f;
            const float hx = cx + std::cos(a) * dialR;
            const float hy = cy + std::sin(a) * dialR;
            SolidBrush halo(
                gfx::G(A(gfx::Alpha(gfx::T.accent, 40 + (int)(30.0f * pulse)))));
            const float hr = (4.0f + 1.6f * pulse) * s;
            g.FillEllipse(&halo, hx - hr, hy - hr, hr * 2.0f, hr * 2.0f);
            SolidBrush head(gfx::G(A(gfx::T.ivory, 235)));
            const float hd = 1.8f * s;
            g.FillEllipse(&head, hx - hd, hy - hd, hd * 2.0f, hd * 2.0f);
        }
    }

    // The seal itself, alive inside the dial.
    const float ma = gfx::EaseOutQuint(gfx::Clamp01(t_ / 0.46f));
    PaintIntroMark(g, PointF(cx, cy), (0.24f + 0.76f * ma) * out,
                   0.97f + 0.03f * ma);

    // The wordmark assembles character by character rather than fading in.
    {
        const std::wstring brand = L"MEGA HACK";
        const float tracking = 3.6f * s;
        std::vector<float> adv(brand.size(), 0.0f);
        float total = tracking * (float)(brand.size() - 1);
        for (size_t i = 0; i < brand.size(); ++i) {
            adv[i] = gfx::Measure(g, std::wstring(1, brand[i]), *fModalTitle_).Width;
            total += adv[i];
        }
        float x = cx - total * 0.5f;
        for (size_t i = 0; i < brand.size(); ++i) {
            const float a = gfx::EaseOutQuint(
                gfx::Clamp01((t_ - 0.12f - (float)i * 0.022f) / 0.30f));
            if (a > 0.002f && brand[i] != L' ')
                gfx::Text(g, std::wstring(1, brand[i]), *fModalTitle_,
                          RectF(x, 256.0f * s + (1.0f - a) * 8.0f * s - textLift,
                                adv[i] + 2.0f * s, 26.0f * s),
                          AT(gfx::T.ivory, a), StringAlignmentNear,
                          StringAlignmentCenter);
            x += adv[i] + tracking;
        }
    }

    // Segmented boot scale: the same instrument language as the signal panel,
    // with a live head instead of a bar.
    {
        const float sa = gfx::EaseOutQuint(gfx::Clamp01((t_ - 0.36f) / 0.42f));
        if (sa > 0.002f) {
            const int N = 41;
            const float tw = 2.0f * s;
            const float gap = 6.0f * s;
            const float totalW = N * tw + (N - 1) * gap;
            const float x0 = cx - totalW * 0.5f;
            const float y0 = 326.0f * s - textLift;
            int lit = (int)std::lround(p * (float)N);
            if (lit < 0) lit = 0;
            if (lit > N) lit = N;
            for (int i = 0; i < N; ++i) {
                const bool on = i < lit;
                const bool head = on && i == lit - 1 && p > 0.01f;
                const float h = (i % 10 == 0 ? 10.0f : 6.5f) * s;
                const float x = x0 + (float)i * (tw + gap);
                if (head) {
                    SolidBrush hg(gfx::G(AT(
                        gfx::Alpha(gfx::T.accent, 34 + (int)(26.0f * pulse)), sa)));
                    const float gr = 5.0f * s;
                    g.FillEllipse(&hg, x + tw * 0.5f - gr, y0 + 8.0f * s - gr,
                                  gr * 2.0f, gr * 2.0f);
                }
                const int al = on ? (head ? 245 : 170) : 72;
                gfx::FillRound(
                    g, RectF(x, y0 + 8.0f * s - h, tw, h), tw * 0.5f,
                    AT(gfx::Alpha(on ? gfx::T.accent : gfx::T.borderHi, al), sa));
            }

            std::wstring pct =
                std::to_wstring((int)std::lround(p * 100.0f)) + L"%";
            gfx::Text(g, pct, *fMono_, RectF(x0, y0 + 15.0f * s, totalW, 16.0f * s),
                      AT(gfx::Alpha(gfx::T.textDim, 210), sa), StringAlignmentCenter,
                      StringAlignmentCenter);
        }
    }
}

void App::PaintIntroMark(Graphics& g, const PointF& c, float alpha, float scale) {
    if (alpha <= 0.002f) return;
    const float s = scale_;
    auto C = [&](gfx::Color col, float mul = 1.0f) {
        return gfx::G(gfx::Alpha(col, (int)std::lround(col.a * alpha * mul)));
    };

    const float R = 46.0f * s * scale;

    // Two outward pulses, offset so the seal breathes continuously.
    for (int k = 0; k < 2; ++k) {
        const float p = std::fmod(t_ * 0.62f + k * 0.5f, 1.0f);
        const float rr = R + 4.0f * s + p * 20.0f * s;
        Pen pen(C(gfx::T.accent, 0.16f * (1.0f - p)), 1.0f * s);
        g.DrawEllipse(&pen, c.X - rr, c.Y - rr, rr * 2.0f, rr * 2.0f);
    }

    Pen base(C(gfx::T.borderHi, 0.55f), 1.0f * s);
    g.DrawEllipse(&base, c.X - R, c.Y - R, R * 2.0f, R * 2.0f);

    // Opposing brass arcs turn the seal into a mechanism.
    Pen arc(C(gfx::T.accent, 0.92f), 1.8f * s);
    arc.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawArc(&arc, c.X - R, c.Y - R, R * 2.0f, R * 2.0f,
              -90.0f + t_ * 96.0f, 118.0f);
    Pen arc2(C(gfx::T.accent, 0.30f), 1.2f * s);
    arc2.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawArc(&arc2, c.X - R, c.Y - R, R * 2.0f, R * 2.0f,
              -90.0f - t_ * 64.0f + 180.0f, 76.0f);

    const float ir = R - 12.0f * s;
    SolidBrush disc(C(gfx::T.surfaceHi, 0.96f));
    g.FillEllipse(&disc, c.X - ir, c.Y - ir, ir * 2.0f, ir * 2.0f);
    Pen rim(C(gfx::T.borderHi, 0.5f), 1.0f * s);
    g.DrawEllipse(&rim, c.X - ir, c.Y - ir, ir * 2.0f, ir * 2.0f);

    // A live patch trace inside the seal, clipped to the inner plate.
    GraphicsState gs = g.Save();
    GraphicsPath clip;
    const float cr = ir - 3.0f * s;
    clip.AddEllipse(c.X - cr, c.Y - cr, cr * 2.0f, cr * 2.0f);
    g.SetClip(&clip, CombineModeIntersect);
    const int N = 21;
    PointF pts[N];
    const float span = ir * 1.42f;
    for (int i = 0; i < N; ++i) {
        const float u = (float)i / (float)(N - 1);
        const float env = std::sin(u * 3.14159265f);
        const float x = c.X - span * 0.5f + span * u;
        const float y = c.Y + std::sin(u * 10.0f - t_ * 6.0f) * 5.2f * s * env +
                        std::sin(u * 4.2f + t_ * 2.1f) * 2.2f * s * env;
        pts[i] = PointF(x, y);
    }
    Pen halo(C(gfx::T.ivory, 0.50f), 1.0f * s);
    halo.SetLineJoin(LineJoinRound);
    g.DrawLines(&halo, pts, N);
    Pen trace(C(gfx::T.accent, 0.95f), 1.6f * s);
    trace.SetLineJoin(LineJoinRound);
    trace.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawLines(&trace, pts, N);
    g.Restore(gs);
}

void App::PaintTitleBar(Graphics& g, float a) {
    if (a <= 0.002f) return;
    const float s = scale_;
    auto A = [&](gfx::Color c, float mul = 1.0f) {
        return gfx::Alpha(c, (int)std::lround(c.a * a * mul));
    };

    // Layered chrome: a hair lighter than the canvas, with a drawn-in base rule.
    SolidBrush chrome(gfx::G(A(gfx::T.bg1)));
    g.FillRectangle(&chrome, RectF(0, 0, width_, titleBar_.Height));

    float ruleW = statusPanel_.Width * gfx::EaseOutQuint(a);
    gfx::FillRound(g, RectF(statusPanel_.X, titleBar_.GetBottom() - 1.0f * s,
                            ruleW, 1.0f * s),
                   0.5f * s, A(gfx::T.border, 0.85f));

    float markH = logoRect_.Height * gfx::EaseOutQuint(a);
    gfx::FillRound(g, RectF(logoRect_.X, logoRect_.Y + (logoRect_.Height - markH) * 0.5f,
                            logoRect_.Width, markH),
                   1.5f * s, A(gfx::T.accent));

    float slide = (1.0f - a) * 4.0f * s;
    float tx = logoRect_.GetRight() + 11.0f * s + slide;
    gfx::Text(g, L"Mega Hack", *fLogo_, RectF(tx, 8.0f * s, 260.0f * s, 32.0f * s),
              A(gfx::T.text), StringAlignmentNear, StringAlignmentCenter);
    float wm = gfx::Measure(g, L"Mega Hack", *fLogo_).Width;
    gfx::Text(g, L"Patcher", *fLabel_,
              RectF(tx + wm + 7.0f * s, 8.0f * s, 120.0f * s, 32.0f * s),
              A(gfx::T.textFaint), StringAlignmentNear, StringAlignmentCenter);

    auto windowButton = [&](const RectF& r, gfx::Anim& hov, gfx::Icon icon) {
        float h = hov.value;
        if (h > 0.001f)
            gfx::FillRound(g, r, 6.0f * s, gfx::C(255, 255, 255, (int)(16 * h * a)));
        float is = 13.0f * s;
        RectF ir(r.X + (r.Width - is) * 0.5f, r.Y + (r.Height - is) * 0.5f, is, is);
        gfx::Color ic = gfx::Lerp(gfx::T.textDim, gfx::T.text, h);
        gfx::DrawIcon(g, icon, ir, A(ic), 1.5f * s);
    };
    windowButton(minRect_, minHover_, gfx::Icon::Minimize);
    windowButton(closeRect_, closeHover_, gfx::Icon::Close);
}

std::wstring App::StateWord() const {
    if (running_) return L"PATCHING";
    if (stage_ == Stage::Success) return L"PATCHED";
    if (stage_ == Stage::Error) return L"FAULT";
    if (!detected_) return L"SCANNING";
    if (Trim(folder_.Text()).empty() || !folderValid_) return L"NO TARGET";
    if (versions_.empty() && versionsFailed_) return L"OFFLINE";
    return L"STANDBY";
}

std::wstring App::StateLine() const {
    if (running_) return FriendlyStage(stageText_);
    if (stage_ == Stage::Success) return L"Archive verified and written to disk";
    if (stage_ == Stage::Error) return L"The last run did not complete";
    if (!detected_) return L"Looking for Geometry Dash";
    std::wstring dir = Trim(folder_.Text());
    if (dir.empty()) return L"Choose a game folder to begin";
    if (!folderValid_) return L"That folder does not exist";
    if (versions_.empty()) {
        if (versionsFailed_) return L"Build list offline \u2014 retrying";
        return L"Reading the build list";
    }
    return L"Target folder ready";
}

std::wstring App::BuildTag() const {
    if (versions_.empty() || versionIndex_ < 0 || versionIndex_ >= (int)versions_.size())
        return L"BUILD \u2014";
    return L"BUILD " + Utf8ToWide(versions_[versionIndex_]);
}

gfx::Color App::StateColor() const {
    if (running_) return gfx::T.accent;
    if (stage_ == Stage::Success) return gfx::T.success;
    if (stage_ == Stage::Error) return gfx::T.danger;
    if (!detected_ || Trim(folder_.Text()).empty() || !folderValid_)
        return gfx::T.textDim;
    return gfx::T.text;
}

// Static part of the signal: the guide rails, the centreline and the scale
// ticks. These never move, so they live in the still cache and are overlaid by
// the animated trace.
void App::PaintSignalGuide(Graphics& g, float a) {
    if (a <= 0.002f) return;
    const float s = scale_;
    auto A = [&](gfx::Color c, float mul = 1.0f) {
        return gfx::Alpha(c, (int)std::lround(c.a * a * mul));
    };

    const RectF wr = waveRect_;
    const float cy = wr.Y + wr.Height * 0.5f;
    Pen guidePen(gfx::G(A(gfx::Alpha(gfx::T.border, 22))), 1.0f * s);
    g.DrawLine(&guidePen, wr.X, wr.Y + wr.Height * 0.25f, wr.GetRight(),
               wr.Y + wr.Height * 0.25f);
    g.DrawLine(&guidePen, wr.X, wr.Y + wr.Height * 0.75f, wr.GetRight(),
               wr.Y + wr.Height * 0.75f);
    gfx::FillRound(g, RectF(wr.X, cy, wr.Width, 1.0f * s), 0.5f * s,
                   A(gfx::Alpha(gfx::T.border, 90)));

    Pen scalePen(gfx::G(A(gfx::Alpha(gfx::T.border, 105))), 1.0f * s);
    for (int i = 0; i <= 8; i++) {
        float x = wr.X + wr.Width * (float)i / 8.0f;
        float h = (i % 2 == 0) ? 4.0f * s : 2.5f * s;
        g.DrawLine(&scalePen, x, wr.GetBottom() - h, x, wr.GetBottom());
    }
}

// Animated part of the signal: the travelling trace, its fill and the meter.
// This is the only thing redrawn on a still frame, so the cached chrome can be
// reused without the previous trace remaining underneath it.
void App::PaintSignalTrace(Graphics& g, float a) {
    if (a <= 0.002f) return;
    const float s = scale_;
    auto A = [&](gfx::Color c, float mul = 1.0f) {
        return gfx::Alpha(c, (int)std::lround(c.a * a * mul));
    };

    const bool scanning = !detected_;
    const bool success = stage_ == Stage::Success;
    const bool failed = stage_ == Stage::Error;
    const bool hasReading = running_ || success || failed;
    const bool showHead = running_ || success;
    const float frac = hasReading ? gfx::Clamp01(progressShown_.value / 100.0f) : 0.0f;
    const float act = running_ ? 1.0f : gfx::Clamp01(runHover_.value);

    const gfx::Color cIdle = gfx::Lerp(gfx::T.textFaint, gfx::T.accent, act * 0.8f);
    const gfx::Color cScan = gfx::T.textFaint;
    const gfx::Color cRun  = gfx::T.accent;
    const gfx::Color cOk   = gfx::T.success;
    const gfx::Color cFail = gfx::T.danger;
    const gfx::Color modes[5] = {cIdle, cScan, cRun, cOk, cFail};
    float cr = 0.0f, cg = 0.0f, cb = 0.0f;
    for (int i = 0; i < 5; ++i) {
        cr += modes[i].r * waveW_[i];
        cg += modes[i].g * waveW_[i];
        cb += modes[i].b * waveW_[i];
    }
    const gfx::Color wc = gfx::C((int)std::lround(cr), (int)std::lround(cg),
                                 (int)std::lround(cb));

    const RectF wr = waveRect_;
    const float cy = wr.Y + wr.Height * 0.5f;

    // Height, wavelength and speed all ride the same weights, so a mode
    // change grows/shrinks the trace and bends its period instead of jumping
    // to a different amplitude and spatial frequency in one frame.
    const float ampBase =
        waveW_[0] * (6.8f + act * 5.0f) +
        waveW_[1] * 6.6f +
        waveW_[2] * (13.0f + 4.0f * std::sin(t_ * 2.1f)) +
        waveW_[3] * 3.6f +
        waveW_[4] * 10.5f;
    const float amp = (ampBase + kick_ * 7.0f) * s;

    const float a1 = waveW_[0] * 0.58f + waveW_[1] * 0.60f + waveW_[2] * 0.58f +
                     waveW_[3] * 0.62f + waveW_[4] * 0.72f;
    const float a2 = waveW_[0] * 0.28f + waveW_[1] * 0.25f + waveW_[2] * 0.27f +
                     waveW_[3] * 0.25f + waveW_[4] * 0.30f;
    const float a3 = waveW_[0] * 0.14f + waveW_[1] * 0.15f + waveW_[2] * 0.15f +
                     waveW_[3] * 0.13f + waveW_[4] * 0.20f;
    const float k1 = waveW_[0] * 0.024f + waveW_[1] * 0.048f + waveW_[2] * 0.042f +
                     waveW_[3] * 0.030f + waveW_[4] * 0.040f;
    const float k2 = waveW_[0] * 0.050f + waveW_[1] * 0.096f + waveW_[2] * 0.084f +
                     waveW_[3] * 0.060f + waveW_[4] * 0.100f;
    const float k3 = waveW_[0] * 0.088f + waveW_[1] * 0.150f + waveW_[2] * 0.150f +
                     waveW_[3] * 0.100f + waveW_[4] * 0.170f;

    // A soft limiter: peaks are rounded instead of clipped flat, so a busy
    // packet riding a high-amplitude mode still reads as a wave.
    auto softClip = [](float v) -> float {
        const float mag = std::fabs(v);
        if (mag <= 0.85f) return v;
        const float lim = 0.85f + 0.15f * std::tanh((mag - 0.85f) / 0.15f);
        return v < 0.0f ? -lim : lim;
    };

    auto sampleY = [&](float nx) -> float {
        const float x = nx * wr.Width;
        float v = a1 * std::sin(x * k1 - wavePh1_) +
                  a2 * std::sin(x * k2 - wavePh2_) +
                  a3 * std::sin(x * k3 - wavePh3_);
        // Slow swell along the length so the trace thickens and thins instead
        // of reading as one uniform sine.
        v *= 0.86f + 0.14f * std::sin(nx * 5.0f - t_ * 0.35f);
        // A soft energy packet travels the trace, lifting the crests it passes.
        // It is a smooth gaussian, so it adds life without adding jagged noise.
        const float pc = 0.5f + 0.34f * std::sin(t_ * 0.30f);
        const float u = (nx - pc) / 0.18f;
        v *= 1.0f + 0.22f * std::exp(-u * u);
        return cy + softClip(v) * amp;
    };

    // Two-pixel sampling is plenty for a smooth trace at this size; the old
    // 1.5 px grid built ~100 more points per frame for no visible gain.
    int count = 2 + (int)(wr.Width / std::max(1.0f, 2.0f * s));
    count = std::min(count, 512);
    std::vector<PointF> pts;
    pts.reserve(count);
    for (int i = 0; i < count; i++)
        pts.emplace_back(wr.X + wr.Width * (float)i / (float)(count - 1),
                         sampleY((float)i / (float)(count - 1)));

    float fillFrac = showHead ? frac : 1.0f;
    if (hasReading || act > 0.01f) {
        const float baseY = wr.GetBottom() - 5.0f * s;
        GraphicsPath fill;
        fill.StartFigure();
        fill.AddLine(PointF(wr.X, baseY), pts[0]);
        fill.AddLines(pts.data(), count);
        fill.AddLine(pts[count - 1], PointF(wr.GetRight(), baseY));
        fill.AddLine(PointF(wr.GetRight(), baseY), PointF(wr.X, baseY));
        fill.CloseFigure();
        GraphicsState ws = g.Save();
        g.SetClip(RectF(wr.X, wr.Y - 2.0f * s, wr.Width * fillFrac, wr.Height + 4.0f * s),
                  CombineModeIntersect);
        // Vertical falloff instead of a flat wash: the signal reads as a
        // luminous volume under the line rather than a painted block.
        LinearGradientBrush fb(RectF(wr.X, wr.Y, wr.Width, wr.Height),
                               gfx::G(A(gfx::Alpha(wc, 54))),
                               gfx::G(A(gfx::Alpha(wc, 3))),
                               LinearGradientModeVertical);
        g.FillPath(&fb, &fill);
        g.Restore(ws);
    }

    Pen ghost(gfx::G(A(gfx::Alpha(wc, 70))), 1.2f * s);
    ghost.SetLineJoin(LineJoinRound);
    g.DrawLines(&ghost, pts.data(), count);

    if (showHead) {
        GraphicsState ws = g.Save();
        g.SetClip(RectF(wr.X, wr.Y - 2.0f * s, wr.Width * frac, wr.Height + 4.0f * s),
                  CombineModeIntersect);
        Pen glow(gfx::G(A(gfx::Alpha(wc, 24))), 4.2f * s);
        glow.SetLineJoin(LineJoinRound);
        g.DrawLines(&glow, pts.data(), count);
        Pen live(gfx::G(A(gfx::Alpha(wc, 235))), 1.6f * s);
        live.SetLineJoin(LineJoinRound);
        g.DrawLines(&live, pts.data(), count);
        g.Restore(ws);
    } else {
        Pen glow(gfx::G(A(gfx::Alpha(wc, 16))), 3.8f * s);
        glow.SetLineJoin(LineJoinRound);
        g.DrawLines(&glow, pts.data(), count);
        Pen live(gfx::G(A(gfx::Alpha(wc, failed ? 225.0f : 175.0f))), 1.5f * s);
        live.SetLineJoin(LineJoinRound);
        g.DrawLines(&live, pts.data(), count);
    }

    if (showHead) {
        float px = wr.X + wr.Width * std::max(0.004f, std::min(0.996f, frac));
        float py = sampleY(std::max(0.004f, std::min(0.996f, frac)));
        SolidBrush halo(gfx::G(A(gfx::Alpha(wc, 34))));
        g.FillEllipse(&halo, px - 6.5f * s, py - 6.5f * s, 13.0f * s, 13.0f * s);
        SolidBrush core(gfx::G(A(gfx::Alpha(wc, 245))));
        g.FillEllipse(&core, px - 2.0f * s, py - 2.0f * s, 4.0f * s, 4.0f * s);
    }

    if (scanning) {
        // A slow radar sweep across the trace makes the search legible as
        // motion rather than just another idle waveform.
        float nx = 0.5f + 0.5f * std::sin(t_ * 0.55f);
        float px = wr.X + wr.Width * nx;
        Pen beam(gfx::G(A(gfx::Alpha(wc, 34))), 1.0f * s);
        g.DrawLine(&beam, px, wr.Y + 4.0f * s, px, wr.GetBottom() - 4.0f * s);
        float py = sampleY(nx);
        SolidBrush halo(gfx::G(A(gfx::Alpha(wc, 28))));
        g.FillEllipse(&halo, px - 4.5f * s, py - 4.5f * s, 9.0f * s, 9.0f * s);
        SolidBrush core(gfx::G(A(gfx::Alpha(wc, 175))));
        g.FillEllipse(&core, px - 1.5f * s, py - 1.5f * s, 3.0f * s, 3.0f * s);
    }

    // ── segmented scale ─────────────────────────────────────────────────────
    const int N = 64;
    const float gap = 3.0f * s;
    const float tw = (meterRect_.Width - gap * (N - 1)) / (float)N;
    int filled = (int)std::lround(gfx::Clamp01(progressShown_.value / 100.0f) * N);
    if (success) filled = N;
    if (!hasReading) filled = 0;

    for (int i = 0; i < N; i++) {
        float h = (i % 8 == 7) ? meterRect_.Height : meterRect_.Height - 2.5f * s;
        RectF seg(meterRect_.X + i * (tw + gap), meterRect_.GetBottom() - h, tw, h);
        gfx::Color c;
        int alpha;
        if (i < filled) {
            c = wc;
            alpha = (running_ && i == filled - 1)
                        ? (int)(200 + 55 * (0.5f + 0.5f * std::sin(t_ * 6.0f)))
                        : 235;
        } else {
            c = gfx::T.border;
            float shimmer = 0.5f + 0.5f * std::sin(t_ * 2.2f - i * 0.38f);
            alpha = 74 + (int)(34.0f * shimmer);
            if (i % 8 == 7) alpha += 16;
        }
        // Square corners on a 7x8 px segment are indistinguishable from a 1 px
        // radius, and skipping the per-segment rounded path removes 64 path
        // constructions from every animated frame.
        SolidBrush b(gfx::G(A(gfx::Alpha(c, alpha))));
        g.FillRectangle(&b, seg);
    }
}

// Draws the trace under the same entrance transform the status panel uses, so
// a separately painted layer lines up exactly with its body.
void App::PaintSignalLayer(Graphics& g, float a) {
    if (a <= 0.002f) return;
    GraphicsState st = g.Save();
    g.TranslateTransform(0.0f, (1.0f - a) * 8.0f * scale_);
    PaintSignalTrace(g, a);
    g.Restore(st);
}

void App::PaintStatus(Graphics& g, float a) {
    if (a <= 0.002f) return;
    const float s = scale_;
    auto A = [&](gfx::Color c, float mul = 1.0f) {
        return gfx::Alpha(c, (int)std::lround(c.a * a * mul));
    };

    GraphicsState panelState = g.Save();
    g.TranslateTransform(0.0f, (1.0f - a) * 8.0f * s);

    const bool scanning = !detected_;
    const bool success = stage_ == Stage::Success;
    const bool failed = stage_ == Stage::Error;
    const bool hasReading = running_ || success || failed;
    const bool showHead = running_ || success;
    const float frac = hasReading ? gfx::Clamp01(progressShown_.value / 100.0f) : 0.0f;
    const float act = running_ ? 1.0f : gfx::Clamp01(runHover_.value);

    // Trace colour shares the mode weights so it crossfades with the shape
    // instead of switching at a hard boundary.
    const gfx::Color cIdle = gfx::Lerp(gfx::T.textFaint, gfx::T.accent, act * 0.8f);
    const gfx::Color cScan = gfx::T.textFaint;
    const gfx::Color cRun  = gfx::T.accent;
    const gfx::Color cOk   = gfx::T.success;
    const gfx::Color cFail = gfx::T.danger;
    const gfx::Color modes[5] = {cIdle, cScan, cRun, cOk, cFail};
    float cr = 0.0f, cg = 0.0f, cb = 0.0f;
    for (int i = 0; i < 5; ++i) {
        cr += modes[i].r * waveW_[i];
        cg += modes[i].g * waveW_[i];
        cb += modes[i].b * waveW_[i];
    }
    gfx::Color wc = gfx::C((int)std::lround(cr), (int)std::lround(cg),
                           (int)std::lround(cb));

    // Instrument body, lifted a hair off the canvas.
    gfx::GlowRound(g, statusPanel_, 12.0f * s, A(gfx::C(0, 0, 0, 120)), 14.0f * s, 5);
    gfx::FillRoundVGradient(g, statusPanel_, 12.0f * s, A(gfx::T.bg2), A(gfx::T.bg1));
    gfx::Color edge = gfx::Lerp(gfx::T.border, gfx::T.accent, act * 0.30f);
    gfx::StrokeRound(g, statusPanel_, 12.0f * s, A(edge), 1.0f);
    gfx::FillRound(g, RectF(statusPanel_.X + 14.0f * s, statusPanel_.Y + 1.0f * s,
                            statusPanel_.Width - 28.0f * s, 1.0f * s),
                   0.5f * s, A(gfx::C(255, 255, 255, 9)));

    // Micro header. The index mark breathes while the instrument is working.
    float markPulse = running_ ? (0.58f + 0.42f * std::sin(t_ * 4.6f))
                     : scanning ? (0.68f + 0.32f * std::sin(t_ * 2.2f))
                                : 1.0f;
    gfx::FillRound(g, RectF(statusMicro_.X, statusMicro_.Y + 2.0f * s, 2.0f * s, 9.0f * s),
                   1.0f * s, A(gfx::Alpha(gfx::T.accent, (int)(255.0f * markPulse))));
    gfx::Text(g, L"PATCH SIGNAL", *fMicro_,
              RectF(statusMicro_.X + 11.0f * s, statusMicro_.Y - 4.0f * s,
                    statusMicro_.Width - 11.0f * s, 20.0f * s),
              A(gfx::T.textFaint), StringAlignmentNear, StringAlignmentCenter);
    gfx::Text(g, BuildTag(), *fMicro_,
              RectF(statusMicro_.X, statusMicro_.Y - 4.0f * s,
                    statusMicro_.Width, 20.0f * s),
              A(gfx::T.textDim), StringAlignmentFar, StringAlignmentCenter);

    // State word.
    float sa = gfx::EaseOutQuint(stateAnim_.value);
    gfx::Text(g, StateWord(), *fState_,
              RectF(statusWord_.X, statusWord_.Y + (1.0f - sa) * 6.0f * s,
                    statusWord_.Width, statusWord_.Height),
              A(gfx::Alpha(StateColor(), (int)std::lround(255.0f * sa))),
              StringAlignmentNear, StringAlignmentCenter);

    // Stage line.
    float la = gfx::EaseOutQuint(lineAnim_.value);
    gfx::Color lc = gfx::Lerp(gfx::T.textDim, StateColor(), 0.38f);
    gfx::Text(g, StateLine(), *fDetail_,
              RectF(statusLine_.X, statusLine_.Y + (1.0f - la) * 4.0f * s,
                    statusLine_.Width, statusLine_.Height),
              A(gfx::Alpha(lc, (int)std::lround(255.0f * la))),
              StringAlignmentNear, StringAlignmentCenter);

    // Large numeric reading.
    if (hasReading) {
        int val = (int)std::lround(gfx::Clamp01(progressShown_.value / 100.0f) * 100.0f);
        std::wstring num = std::to_wstring(val);
        while (num.size() < 3) num = L"0" + num;
        gfx::Color pc = wc;
        gfx::Text(g, num, *fPct_,
                  RectF(statusPct_.X, statusPct_.Y, statusPct_.Width - 20.0f * s,
                        statusPct_.Height),
                  A(pc), StringAlignmentFar, StringAlignmentCenter);
        gfx::Text(g, L"%", *fMicro_,
                  RectF(statusPct_.GetRight() - 18.0f * s, statusPct_.Y + 14.0f * s,
                        18.0f * s, 16.0f * s),
                  A(gfx::Alpha(pc, 190)), StringAlignmentFar, StringAlignmentCenter);
    } else {
        gfx::Text(g, L"000", *fPct_,
                  RectF(statusPct_.X, statusPct_.Y, statusPct_.Width - 20.0f * s,
                        statusPct_.Height),
                  A(gfx::Alpha(gfx::T.textFaint, 115)),
                  StringAlignmentFar, StringAlignmentCenter);
        gfx::Text(g, L"%", *fMicro_,
                  RectF(statusPct_.GetRight() - 18.0f * s, statusPct_.Y + 14.0f * s,
                        18.0f * s, 16.0f * s),
                  A(gfx::Alpha(gfx::T.textFaint, 85)),
                  StringAlignmentFar, StringAlignmentCenter);
    }

    PaintSignalGuide(g, a);

    g.Restore(panelState);
}

void App::PaintFormLabel(Graphics& g, const RectF& r, const wchar_t* index,
                         const wchar_t* label, float alpha) {
    if (alpha <= 0.002f) return;
    const float s = scale_;
    auto A = [&](gfx::Color c) {
        return gfx::Alpha(c, (int)std::lround(c.a * alpha));
    };
    SizeF is = gfx::Measure(g, index, *fMicro_);
    gfx::Text(g, index, *fMicro_, RectF(r.X, r.Y, 24.0f * s, r.Height),
              A(gfx::T.textFaint), StringAlignmentNear, StringAlignmentCenter);
    float tx = r.X + is.Width + 8.0f * s;
    SizeF ts = gfx::Measure(g, label, *fMicro_);
    gfx::Text(g, label, *fMicro_, RectF(tx, r.Y, ts.Width + 4.0f * s, r.Height),
              A(gfx::T.textDim), StringAlignmentNear, StringAlignmentCenter);
    float lx = tx + ts.Width + 12.0f * s;
    float lw = r.GetRight() - lx;
    if (lw > 1.0f)
        gfx::FillRound(g, RectF(lx, r.Y + r.Height * 0.5f, lw, 1.0f * s),
                       0.5f * s, A(gfx::Alpha(gfx::T.border, 150)));
}

void App::PaintForm(Graphics& g, const UiContext& ctx) {
    const float s = scale_;
    const float aFolder = Ease(0.18f, 0.55f);
    const float aVersion = Ease(0.25f, 0.55f);
    const float aRun = Ease(0.32f, 0.55f);
    if (aFolder <= 0.002f && aVersion <= 0.002f && aRun <= 0.002f) return;

    // Folder row
    if (aFolder > 0.002f) {
        GraphicsState gs = g.Save();
        g.TranslateTransform(0.0f, (1.0f - aFolder) * 10.0f * s);
        PaintFormLabel(g, labelFolder_, L"01", L"GAME FOLDER", aFolder);

        UiContext wc = ctx;
        wc.alpha = aFolder;
        folder_.Paint(g, wc);
        PaintBrowseButton(g, aFolder);
        g.Restore(gs);
    }

    // Version row, with the primary action sitting beside it.
    if (aVersion > 0.002f) {
        GraphicsState gs = g.Save();
        g.TranslateTransform(0.0f, (1.0f - aVersion) * 10.0f * s);
        PaintFormLabel(g, labelVersion_, L"02", L"VERSION", aVersion);

        UiContext wc = ctx;
        wc.alpha = aVersion;
        version_.PaintControl(g, wc);

        if (keyboardFocus_ && focusIndex_ == 2 && !version_.IsOpen()) {
            float full = versionRect_.Width - 12.0f * s;
            gfx::FillRound(g,
                           RectF(versionRect_.X + 6.0f * s,
                                 versionRect_.GetBottom() - 2.5f * s, full, 2.0f * s),
                           1.0f * s,
                           gfx::Alpha(gfx::T.accent, (int)(160.0f * aVersion)));
        }
        g.Restore(gs);
    }

    if (aRun > 0.002f) {
        GraphicsState gs = g.Save();
        g.TranslateTransform(0.0f, (1.0f - aRun) * 10.0f * s);
        PaintRunButton(g, aRun);
        g.Restore(gs);
    }
}

void App::PaintRevealWireframes(Graphics& g, float) {
    const float s = scale_;

    // Each outline is drawn a beat before its element finishes fading in, then
    // dissolves as the solid surface takes over — the line becomes the element.
    auto trace = [&](const RectF& r, float radius, float delay) {
        const float op = Ease(std::max(0.0f, delay - 0.16f), 0.38f);
        const float fade = 1.0f - Ease(delay + 0.14f, 0.36f);
        if (fade <= 0.02f) return;

        if (op > 0.15f) {
            const int fillA = (int)std::lround(13.0f * fade * op);
            if (fillA > 0)
                gfx::FillRound(g, r, radius, gfx::Alpha(gfx::T.accent, fillA));
        }
        PaintOutlineTrace(g, r, radius, op, (int)std::lround(170.0f * fade),
                          1.1f * s, s);
    };

    // Delays are tuned so each line starts drawing a beat before its element
    // begins to fade in, then dissolves exactly as the solid surface lands.
    trace(statusPanel_, 12.0f * s, 0.16f);
    trace(folderRect_, 9.0f * s, 0.26f);
    trace(browseRect_, 9.0f * s, 0.26f);
    trace(versionRect_, 9.0f * s, 0.33f);
    trace(runRect_, 9.0f * s, 0.40f);
}

void App::PaintBrowseButton(Graphics& g, float a) {
    if (a <= 0.002f) return;
    const float s = scale_;
    auto A = [&](gfx::Color c, float mul = 1.0f) {
        return gfx::Alpha(c, (int)std::lround(c.a * a * mul));
    };
    float hov = browseHover_.value;
    float pr = browsePress_.value;
    RectF r = browseRect_;
    r.Offset(0.0f, 1.0f * s * pr);

    gfx::FillRound(g, r, 9.0f * s, A(gfx::Lerp(gfx::T.surface, gfx::T.surfaceHi, hov)));
    gfx::StrokeRound(g, r, 9.0f * s, A(gfx::Lerp(gfx::T.border, gfx::T.borderHi, hov)), 1.0f);

    std::wstring label = L"Browse";
    SizeF ts = gfx::Measure(g, label, *fSub_);
    float iconS = 15.0f * s, gap = 7.0f * s;
    float total = iconS + gap + ts.Width;
    float x = r.X + (r.Width - total) * 0.5f;
    float cy = r.Y + r.Height * 0.5f;
    gfx::Color fg = gfx::Lerp(gfx::T.textDim, gfx::T.text, hov);
    gfx::DrawIcon(g, gfx::Icon::Folder, RectF(x, cy - iconS * 0.5f, iconS, iconS), A(fg),
                  1.5f * s);
    gfx::Text(g, label, *fSub_, RectF(x + iconS + gap, r.Y, ts.Width + 4.0f, r.Height), A(fg),
              StringAlignmentNear, StringAlignmentCenter);

    if (keyboardFocus_ && focusIndex_ == 1)
        gfx::StrokeRound(g, RectF(r.X - 3 * s, r.Y - 3 * s, r.Width + 6 * s, r.Height + 6 * s),
                         11.0f * s, A(gfx::Alpha(gfx::T.accent, 160)), 1.2f * s);
}

void App::PaintRunButton(Graphics& g, float a) {
    if (a <= 0.002f) return;
    const float s = scale_;
    auto A = [&](gfx::Color c, float mul = 1.0f) {
        return gfx::Alpha(c, (int)std::lround(c.a * a * mul));
    };
    const bool loading = !running_ && versions_.empty() && versionsLoading_ &&
                         stage_ != Stage::Success && stage_ != Stage::Error;
    const bool offline = !running_ && versions_.empty() && versionsFailed_ &&
                         stage_ != Stage::Success && stage_ != Stage::Error;
    const bool busy = running_ || loading;
    float hov = busy ? 0.0f : runHover_.value;
    float pr = busy ? 0.0f : runPress_.value;

    // Spring-driven scale keeps the hover and press feel alive rather than linear.
    float sc = std::max(0.955f, std::min(1.03f, runSpring_.value));
    RectF base = runRect_;
    float bw = base.Width * sc;
    float bh = base.Height * sc;
    RectF r(base.X + (base.Width - bw) * 0.5f,
            base.Y + (base.Height - bh) * 0.5f - (hov * 0.5f - pr * 1.0f) * s, bw, bh);
    const float radius = 9.0f * s;

    std::wstring label;
    gfx::Icon icon = gfx::Icon::Download;
    bool hasIcon = true;
    bool spinner = false;
    if (running_) {
        label = L"Patching";
        spinner = true;
        hasIcon = false;
    } else if (loading) {
        label = L"Loading builds";
        spinner = true;
        hasIcon = false;
    } else if (offline) {
        label = L"Retry builds";
        icon = gfx::Icon::Refresh;
    } else if (stage_ == Stage::Success) {
        label = L"Patch again";
        icon = gfx::Icon::Refresh;
    } else if (stage_ == Stage::Error) {
        label = L"Try again";
        icon = gfx::Icon::Refresh;
    } else {
        label = L"Install Mega Hack";
        icon = gfx::Icon::Download;
    }

    if (!busy) {
        float sa = (0.55f + 0.45f * hov) * (1.0f - pr * 0.55f);
        gfx::GlowRound(g, RectF(r.X + 1.0f * s, r.Y + 3.0f * s, r.Width - 2.0f * s,
                                r.Height - 1.0f * s),
                       radius, gfx::C(0, 0, 0, (int)(145 * sa)), 8.0f * s, 5);
        gfx::Color fill = gfx::Lerp(gfx::T.ivory, gfx::T.ivoryHi, hov);
        gfx::FillRound(g, r, radius, A(fill));
        gfx::FillRound(g, RectF(r.X + 10.0f * s, r.Y + 1.0f * s, r.Width - 20.0f * s,
                                1.0f * s),
                       0.5f * s, A(gfx::C(255, 255, 255, 80)));
        gfx::StrokeRound(g, r, radius, A(gfx::C(255, 255, 255, 26)), 1.0f);
    } else {
        gfx::FillRound(g, r, radius, A(gfx::T.surfaceHi));
        gfx::StrokeRound(g, r, radius, A(gfx::T.border), 1.0f);
    }

    SizeF ts = gfx::Measure(g, label, *fButton_);
    float iconS = 16.0f * s, gap = 8.0f * s;
    float total = ts.Width + (spinner || hasIcon ? iconS + gap : 0.0f);
    float x = r.X + (r.Width - total) * 0.5f;
    float cy = r.Y + r.Height * 0.5f;
    gfx::Color fg = busy ? gfx::T.textDim : gfx::T.onIvory;

    if (spinner) {
        const float dotR = 1.35f * s;
        const float orbit = 6.2f * s;
        const float phase = std::fmod(t_ * 4.2f, 6.2831853f);
        for (int i = 0; i < 8; i++) {
            float ang = phase + i * 0.7853982f;
            float dotX = x + iconS * 0.5f + std::cos(ang) * orbit;
            float dotY = cy + std::sin(ang) * orbit;
            int alpha = 55 + (int)(200.0f * ((float)i / 7.0f));
            SolidBrush db(gfx::G(A(gfx::Alpha(gfx::T.accent, alpha))));
            g.FillEllipse(&db, dotX - dotR, dotY - dotR, dotR * 2.0f, dotR * 2.0f);
        }
    } else if (hasIcon) {
        float nudge = hov * 0.7f * s;
        gfx::DrawIcon(g, icon, RectF(x, cy - iconS * 0.5f + nudge, iconS, iconS), A(fg),
                      1.7f * s);
    }
    gfx::Text(g, label, *fButton_,
              RectF(x + ((spinner || hasIcon) ? iconS + gap : 0.0f), r.Y, ts.Width + 6.0f,
                    r.Height),
              A(fg), StringAlignmentNear, StringAlignmentCenter);

    if (keyboardFocus_ && focusIndex_ == 3)
        gfx::StrokeRound(g, RectF(r.X - 3 * s, r.Y - 3 * s, r.Width + 6 * s, r.Height + 6 * s),
                         11.0f * s, A(gfx::Alpha(gfx::T.accent, 170)), 1.2f * s);
}

void App::PaintModal(Graphics& g) {
    const float a = modalAnim_.value;
    if (a <= 0.002f) return;
    const float s = scale_;
    auto A = [&](gfx::Color c, float mul = 1.0f) {
        return gfx::Alpha(c, (int)std::lround(c.a * a * mul));
    };

    // Fast internal staging: the card is in place almost immediately, then the
    // seal, label, title and action resolve in a short cascade.
    const float rv = modalReveal_.value;
    const float headIn = gfx::EaseOutCubic(gfx::Clamp01(rv / 0.20f));
    const float sealIn = gfx::EaseOutCubic(gfx::Clamp01(rv / 0.16f));
    const float reveal = gfx::EaseOutQuint(gfx::Clamp01((rv - 0.08f) / 0.34f));
    const float lift = (1.0f - reveal) * 5.0f * s;

    // Toast geometry: docked to the top-right and sliding in from the right
    // edge, with a tiny downward drop so the motion reads vertically too.
    // There is deliberately no scrim -- the window behind it stays live.
    const float sv = std::max(0.0f, std::min(1.15f, modalSpring_.value));
    GraphicsState gs = g.Save();
    g.TranslateTransform((1.0f - sv) * 42.0f * s, (1.0f - sv) * -6.0f * s);

    const float radius = 10.0f * s;
    const float pad = 16.0f * s;
    const float panelW = modalPanel_.Width;
    gfx::Color accent = modalWarn_ ? gfx::T.warning
                        : modalSuccess_ ? gfx::T.success : gfx::T.danger;

    gfx::GlowRound(g, modalPanel_, radius, gfx::C(0, 0, 0, (int)(135 * a)),
                   22.0f * s, 6);
    gfx::FillRound(g, modalPanel_, radius, A(gfx::T.surfaceHi, 0.99f));
    gfx::StrokeRound(g, modalPanel_, radius, A(gfx::T.borderHi), 1.0f);
    gfx::FillRound(g, RectF(modalPanel_.X + 12.0f * s, modalPanel_.Y + 1.0f * s,
                            panelW - 24.0f * s, 1.0f * s),
                   0.5f * s, A(gfx::C(255, 255, 255, 10)));

    // Verdict rail: a slim accent edge rather than a full-height bar.
    const float railH = 26.0f * s * sealIn;
    if (railH > 0.5f) {
        gfx::FillRound(g, RectF(modalPanel_.X + 1.0f * s,
                                modalPanel_.Y + pad + 3.0f * s, 2.0f * s, railH),
                       1.0f * s, A(gfx::Alpha(accent, 205)));
    }

    const float sealS = 34.0f * s;
    const float sealX = modalPanel_.X + pad + 5.0f * s;
    const float sealY = modalPanel_.Y + pad + 3.0f * s;
    RectF seal(sealX, sealY, sealS, sealS);
    const float scx = seal.X + sealS * 0.5f;
    const float scy = seal.Y + sealS * 0.5f;
    const float sr = sealS * 0.5f;

    SolidBrush disc(gfx::G(A(gfx::Alpha(accent, 20), sealIn)));
    g.FillEllipse(&disc, seal);
    gfx::StrokeRound(g, seal, sr, A(gfx::Alpha(accent, 62), sealIn), 1.0f * s);

    // One closed ring for every state; only the glyph inside changes. Ring
    // gaps read as a rendering fault rather than a deliberate mark, so even
    // the error keeps the same solid sweep as a verified patch.
    const float settle = gfx::EaseOutCubic(gfx::Clamp01((rv - 0.02f) / 0.32f));
    if (settle > 0.001f) {
        Pen ring(gfx::G(A(accent)), 1.5f * s);
        ring.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        g.DrawArc(&ring, seal.X, seal.Y, seal.Width, seal.Height, -90.0f,
                  360.0f * settle);
    }

    const float markT = gfx::Clamp01((rv - 0.18f) / 0.30f);
    if (!modalSuccess_) {
        const float crossT = gfx::EaseOutBack(markT);
        if (crossT > 0.001f) {
            const float half = 6.2f * s * std::min(crossT, 1.12f);
            Pen cp(gfx::G(A(accent)), 1.9f * s);
            cp.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            g.DrawLine(&cp, scx - half, scy - half, scx + half, scy + half);
            g.DrawLine(&cp, scx - half, scy + half, scx + half, scy - half);
        }
    } else if (modalWarn_) {
        // Patched but unverified: a clean exclamation, bar then dot.
        const float e = std::min(gfx::EaseOutBack(markT), 1.0f);
        if (e > 0.001f) {
            Pen ep(gfx::G(A(accent)), 1.9f * s);
            ep.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            const float top = scy - 6.0f * s;
            const float len = 8.6f * s * e;
            if (len > 0.4f) g.DrawLine(&ep, scx, top, scx, top + len);
            const float dotT = gfx::Clamp01((rv - 0.34f) / 0.20f);
            if (dotT > 0.001f) {
                const float dr = 1.35f * s * std::min(dotT, 1.0f);
                SolidBrush db(gfx::G(A(accent)));
                g.FillEllipse(&db, RectF(scx - dr, scy + 5.2f * s - dr,
                                          dr * 2.0f, dr * 2.0f));
            }
        }
    } else {
        const float checkT = markT;
        if (checkT > 0.001f) {
            const float is = 14.0f * s;
            RectF chk(scx - is * 0.5f, scy - is * 0.5f, is, is);
            PointF p0(chk.X + chk.Width * 0.17f, chk.Y + chk.Height * 0.55f);
            PointF p1(chk.X + chk.Width * 0.41f, chk.Y + chk.Height * 0.76f);
            PointF p2(chk.X + chk.Width * 0.84f, chk.Y + chk.Height * 0.26f);
            const float l1 = std::hypot(p1.X - p0.X, p1.Y - p0.Y);
            const float l2 = std::hypot(p2.X - p1.X, p2.Y - p1.Y);
            const float run = gfx::EaseOutCubic(checkT) * (l1 + l2);
            Pen cp(gfx::G(A(accent)), 1.9f * s);
            cp.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            cp.SetLineJoin(LineJoinRound);
            if (run <= l1) {
                const float f = l1 > 0.0f ? run / l1 : 0.0f;
                PointF pts[2] = {p0, PointF(p0.X + (p1.X - p0.X) * f,
                                            p0.Y + (p1.Y - p0.Y) * f)};
                g.DrawLines(&cp, pts, 2);
            } else {
                const float f = l2 > 0.0f ? (run - l1) / l2 : 1.0f;
                PointF pts[3] = {p0, p1, PointF(p1.X + (p2.X - p1.X) * f,
                                                p1.Y + (p2.Y - p1.Y) * f)};
                g.DrawLines(&cp, pts, 3);
            }
        }
    }

    const float textX = sealX + sealS + 11.0f * s;
    const float textRight = modalPanel_.GetRight() - pad - 22.0f * s;
    const float textW = std::max(1.0f, textRight - textX);

    gfx::Text(g, modalWarn_ ? L"PATCHED · UNVERIFIED"
                            : modalSuccess_ ? L"PATCHED · VERIFIED"
                                            : L"BLOCKED · REVIEW",
              *fMicro_,
              RectF(textX, modalPanel_.Y + pad - 3.0f * s + lift, textW, 12.0f * s),
              A(gfx::Alpha(accent, 210), headIn), StringAlignmentNear,
              StringAlignmentCenter);

    gfx::Text(g, modalTitle_, *fButton_,
              RectF(textX, modalPanel_.Y + 26.0f * s + lift, textW, 19.0f * s),
              A(gfx::T.text, reveal), StringAlignmentNear, StringAlignmentCenter);

    // One quiet action plus a close X. Both are inside the card, so the rest
    // of the window can keep receiving clicks.
    const float bt = gfx::Clamp01((rv - 0.30f) / 0.34f);
    if (bt > 0.001f) {
        PaintButtonFace(g, modalPrimary_, false,
                        modalSuccess_ ? L"Open folder" : L"Browse",
                        modalPrimaryHover_.value, true, a * bt,
                        gfx::Icon::Folder, true);
    }

    const float ch = modalCloseHover_.value;
    RectF cr = modalCloseRect_;
    if (ch > 0.01f)
        gfx::FillRound(g, cr, 5.0f * s, A(gfx::T.surface, ch));
    const float cs2 = 9.0f * s * (0.94f + 0.06f * ch);
    gfx::DrawIcon(g, gfx::Icon::Cross,
                  RectF(cr.X + (cr.Width - cs2) * 0.5f,
                        cr.Y + (cr.Height - cs2) * 0.5f, cs2, cs2),
                  A(gfx::Lerp(gfx::T.textFaint, gfx::T.text, ch), headIn),
                  1.4f * s);

    // Auto-dismiss readout: the hairline shortens as the card's time runs out
    // and freezes while the pointer is on it.
    if (modalLinger_ > 0.0f) {
        const float frac = gfx::Clamp01(modalLinger_ / kToastLinger);
        const float lw = (panelW - 2.0f * pad) * frac;
        if (lw > 0.5f) {
            gfx::FillRound(g, RectF(modalPanel_.X + pad,
                                    modalPanel_.GetBottom() - 6.0f * s,
                                    lw, 1.5f * s),
                           0.75f * s, A(gfx::Alpha(accent, 95)));
        }
    }

    g.Restore(gs);
}

void App::PaintPicker(Graphics& g) {
    if (!pickerOpen_ || pickerT_ <= 0.001f) return;
    const float s = scale_;

    // The sheet slides into place while the background dims. The plate itself
    // is opaque almost immediately and then simply travels, which is what makes
    // the motion continuous: fading the whole sheet from zero would leave two
    // layers of legible text overlapping for the whole animation, and letting a
    // curve ease out early would leave it standing still for the last frames.
    // The short materialise at the start happens while the sheet is moving
    // fastest, so it reads as arrival rather than as two static layers.
    const float t = gfx::Clamp01(pickerT_);
    float panelA, scrimA, rise;
    if (pickerClosing_) {
        panelA = std::min(1.0f, t * 3.5f);
        scrimA = t;
        rise = -(1.0f - t) * 14.0f * s;
    } else {
        panelA = std::min(1.0f, t / 0.22f);
        scrimA = gfx::EaseOutCubic(std::min(1.0f, t * 1.5f));
        rise = (1.0f - t) * kPickerRise * s;
    }
    const float contentA = gfx::Clamp01(panelA);
    auto A = [&](gfx::Color c, float mul = 1.0f) {
        return gfx::Alpha(c, (int)std::lround(c.a * contentA * mul));
    };

    SolidBrush scrim(Gdiplus::Color((BYTE)std::lround(140.0f * scrimA), 0, 0, 0));
    g.FillRectangle(&scrim, RectF(0, 0, width_, height_));

    // Sub-pixel translation. The sheet travels 22 px over 200 ms, which at
    // 144 Hz is well under one pixel per frame; snapping the offset to whole
    // pixels makes it hold and then jump, and that stepping reads as judder on
    // a high-refresh panel even though the frame rate is locked. Moving at the
    // fractional offset keeps the geometry continuous.
    //
    // All sheet text is drawn with AntiAliasGridFit for the whole open
    // lifetime. Plain grayscale antialiasing advances wider than ClearType --
    // about 3% on a long path -- so switching hints when the sheet settled
    // made every line visibly shrink at the end of the entrance (and jump back
    // wider when it started to leave). Drawing with one hint throughout keeps
    // ClearType's exact advance widths and leaves nothing to switch, so the
    // text neither resizes nor changes weight while the sheet is up;
    // AntiAliasGridFit still follows the sub-pixel travel.
    GraphicsState gs = g.Save();
    g.TranslateTransform(0.0f, rise);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

    const RectF& panel = pickerPanel_;
    gfx::GlowRound(g, panel, 12.0f * s, gfx::C(0, 0, 0, (int)(200 * contentA)),
                   26.0f * s, 6);
    gfx::FillRound(g, panel, 12.0f * s, A(gfx::T.surfaceHi));
    gfx::StrokeRound(g, panel, 12.0f * s, A(gfx::T.borderHi), 1.0f);

    // Header: a quiet index mark and the section label.
    gfx::FillRound(g, RectF(pickerPanel_.X + 20.0f * s, pickerPanel_.Y + 17.0f * s,
                            2.5f * s, 11.0f * s), 1.0f * s, A(gfx::T.accent));
    gfx::TextTracked(g, L"SELECT FOLDER", *fMicro_,
                     PointF(pickerPanel_.X + 30.0f * s, pickerPanel_.Y + 16.0f * s),
                     A(gfx::T.textFaint), 1.6f * s);

    float ch = pickerCloseHover_.value;
    if (ch > 0.01f)
        gfx::FillRound(g, pickerCloseRect_, 8.0f * s, A(gfx::T.surfaceAct, ch));
    gfx::DrawIcon(g, gfx::Icon::Cross,
                  RectF(pickerCloseRect_.X + pickerCloseRect_.Width * 0.5f - 6.5f * s,
                        pickerCloseRect_.Y + pickerCloseRect_.Height * 0.5f - 6.5f * s,
                        13.0f * s, 13.0f * s),
                  A(gfx::Lerp(gfx::T.textDim, gfx::T.text, ch)), 1.6f * s);

    int entryCount = (int)pickerEntries_.size();
    if (!pickerEntries_.empty() && pickerEntries_[0].up) --entryCount;
    std::wstring countText = std::to_wstring(std::max(0, entryCount)) +
                             (pickerAtDrives_ ? L" DRIVES" : L" FOLDERS");
    float countX = pickerPanel_.X + 30.0f * s;
    float countRight = pickerCloseRect_.X - 12.0f * s;
    if (countRight > countX)
        gfx::Text(g, countText, *fMicro_,
                  RectF(countX, pickerPanel_.Y + 12.0f * s, countRight - countX,
                        30.0f * s),
                  A(gfx::Alpha(gfx::T.textFaint, 180)),
                  StringAlignmentFar, StringAlignmentCenter);

    // Path strip with an up control.
    gfx::FillRound(g, pickerPathRect_, 8.0f * s, A(gfx::T.bg0));
    gfx::StrokeRound(g, pickerPathRect_, 8.0f * s, A(gfx::T.border), 1.0f);
    gfx::FillRound(g, RectF(pickerUpRect_.GetRight(), pickerPathRect_.Y + 10.0f * s, 1.0f * s,
                            pickerPathRect_.Height - 20.0f * s),
                   0.5f * s, A(gfx::Alpha(gfx::T.border, 190)));

    bool canUp = !pickerAtDrives_;
    float uh = pickerUpHover_.value;
    if (canUp && uh > 0.01f)
        gfx::FillRound(g, RectF(pickerUpRect_.X + 4.0f * s, pickerUpRect_.Y + 4.0f * s,
                                pickerUpRect_.Width - 8.0f * s,
                                pickerUpRect_.Height - 8.0f * s),
                       6.0f * s, A(gfx::T.surfaceAct, uh));
    {
        GraphicsState us = g.Save();
        g.TranslateTransform(pickerUpRect_.X + pickerUpRect_.Width * 0.5f,
                             pickerUpRect_.Y + pickerUpRect_.Height * 0.5f);
        g.RotateTransform(-90.0f);
        gfx::Color uc = canUp ? gfx::Lerp(gfx::T.textFaint, gfx::T.text, uh)
                              : gfx::Alpha(gfx::T.textFaint, 70);
        gfx::DrawIcon(g, gfx::Icon::ArrowRight, RectF(-6.5f * s, -6.5f * s, 13.0f * s, 13.0f * s),
                      A(uc), 1.7f * s);
        g.Restore(us);
    }

    std::wstring pathText = pickerAtDrives_ ? L"This PC" : pickerDir_;
    gfx::Text(g, pathText, *fSmall_,
              RectF(pickerPathRect_.X + 52.0f * s, pickerPathRect_.Y,
                    pickerPathRect_.Width - 64.0f * s, pickerPathRect_.Height),
              A(pickerAtDrives_ ? gfx::T.textDim : gfx::T.text),
              StringAlignmentNear, StringAlignmentCenter, false, StringTrimmingEllipsisPath);

    // Folder list.
    GraphicsState ls = g.Save();
    g.SetClip(pickerListRect_, CombineModeIntersect);
    // Start at the first row that can be on screen. Large folders then cost
    // the same to paint as small ones, no matter where the list is scrolled.
    int firstVisible = std::max(0, (int)std::floor(pickerScroll_ / pickerRowH_));
    int visibleRows = (int)std::ceil(pickerListRect_.Height / pickerRowH_) + 2;
    int lastVisible = std::min((int)pickerEntries_.size(), firstVisible + visibleRows);
    for (int i = firstVisible; i < lastVisible; ++i) {
        float y = pickerListRect_.Y + (float)i * pickerRowH_ - pickerScroll_;
        if (y + pickerRowH_ < pickerListRect_.Y - 2.0f) continue;
        if (y > pickerListRect_.GetBottom() + 2.0f) break;

        RectF row(pickerListRect_.X + 2.0f * s, y + 1.0f * s,
                  pickerListRect_.Width - 12.0f * s, pickerRowH_ - 2.0f * s);
        bool sel = (i == pickerSel_);
        bool hov = (i == pickerHover_);
        if (sel) gfx::FillRound(g, row, 7.0f * s, A(gfx::T.accentSoft));
        else if (hov)
            gfx::FillRound(g, row, 7.0f * s,
                           A(gfx::Alpha(gfx::T.surfaceAct, 190)));
        if (sel)
            gfx::FillRound(g, RectF(row.X + 1.0f * s, row.Y + 8.0f * s, 2.0f * s,
                                    row.Height - 16.0f * s),
                           1.0f * s, A(gfx::T.accent));

        const PickerEntry& en = pickerEntries_[i];
        float iconS = 15.0f * s;
        float iconX = row.X + 12.0f * s;
        float cy = row.Y + row.Height * 0.5f;
        gfx::Color ic = sel ? gfx::T.accent : (hov ? gfx::T.text : gfx::T.textFaint);
        if (en.up) {
            GraphicsState is = g.Save();
            g.TranslateTransform(iconX + iconS * 0.5f, cy);
            g.RotateTransform(-90.0f);
            gfx::DrawIcon(g, gfx::Icon::ArrowRight,
                          RectF(-iconS * 0.42f, -iconS * 0.42f, iconS * 0.84f, iconS * 0.84f),
                          A(ic), 1.6f * s);
            g.Restore(is);
        } else {
            gfx::DrawIcon(g, en.drive ? gfx::Icon::Box : gfx::Icon::Folder,
                          RectF(iconX, cy - iconS * 0.5f, iconS, iconS), A(ic),
                          1.5f * s);
        }

        gfx::Color tc = sel ? gfx::T.ivory : (hov ? gfx::T.text : gfx::T.textDim);
        float tx = iconX + iconS + 12.0f * s;
        float textRight = en.up ? 10.0f * s : 34.0f * s;
        gfx::Text(g, en.name, *fSub_,
                  RectF(tx, row.Y, row.GetRight() - tx - textRight, row.Height),
                  A(tc), StringAlignmentNear, StringAlignmentCenter);
        if (!en.up) {
            // A quiet enter cue: the row opens on a second click, so the arrow
            // makes that affordance visible without adding another control.
            float cs = 10.0f * s;
            float ca = sel ? 190.0f : (hov ? 140.0f : 62.0f);
            gfx::DrawIcon(g, gfx::Icon::ArrowRight,
                          RectF(row.GetRight() - 26.0f * s, cy - cs * 0.5f, cs, cs),
                          A(gfx::Alpha(gfx::T.textFaint, (int)ca)), 1.4f * s);
        }
    }
    g.Restore(ls);

    // Hold the loading word back briefly: a fast local folder then paints
    // straight to its rows instead of flashing a label for one frame.
    if (pickerLoading_ && pickerEntries_.empty()) {
        if (pickerLoadAge_ > 0.12f) {
            std::wstring label = pickerAtDrives_ ? L"Looking for drives" : L"Reading folder";
            SizeF ts = gfx::Measure(g, label, *fSmall_);
            float dotsW = 26.0f * s;
            float total = ts.Width + 4.0f * s + dotsW;
            float lx = pickerListRect_.X + (pickerListRect_.Width - total) * 0.5f;
            float ly = pickerListRect_.Y + pickerListRect_.Height * 0.5f;
            gfx::Text(g, label, *fSmall_, RectF(lx, ly - 11.0f * s, ts.Width + 4.0f * s,
                                               22.0f * s),
                      A(gfx::Alpha(gfx::T.textFaint, 190)), StringAlignmentNear,
                      StringAlignmentCenter);
            float dotR = 1.5f * s;
            float dx = lx + ts.Width + 10.0f * s;
            for (int i = 0; i < 3; ++i) {
                float pulse = 0.5f + 0.5f * std::sin(t_ * 5.0f - i * 0.7f);
                int da = (int)(50.0f + 165.0f * pulse);
                SolidBrush db(gfx::G(A(gfx::Alpha(gfx::T.accent, da))));
                g.FillEllipse(&db, dx + i * 8.0f * s - dotR, ly - dotR, dotR * 2.0f,
                              dotR * 2.0f);
            }
        }
    } else if (pickerLoadError_) {
        // The folder exists but cannot be enumerated. Say so instead of
        // pretending it has no subfolders and leaving the user guessing.
        const float midY = pickerListRect_.Y + pickerListRect_.Height * 0.5f;
        gfx::Text(g, L"Can't open this folder", *fSmall_,
                  RectF(pickerListRect_.X, midY - 20.0f * s, pickerListRect_.Width,
                        20.0f * s),
                  A(gfx::T.textDim), StringAlignmentCenter,
                  StringAlignmentCenter);
        gfx::Text(g, L"Access may be denied", *fMicro_,
                  RectF(pickerListRect_.X, midY + 2.0f * s, pickerListRect_.Width,
                        18.0f * s),
                  A(gfx::Alpha(gfx::T.textFaint, 190)),
                  StringAlignmentCenter, StringAlignmentCenter);
    } else if (pickerEntries_.empty()) {
        gfx::Text(g, pickerAtDrives_ ? L"No drives available" : L"No subfolders", *fSmall_,
                  pickerListRect_, A(gfx::T.textFaint), StringAlignmentCenter,
                  StringAlignmentCenter);
    } else if (pickerEntries_.size() == 1 && pickerEntries_[0].up) {
        gfx::Text(g, L"No subfolders", *fSmall_,
                  RectF(pickerListRect_.X + 41.0f * s,
                        pickerListRect_.Y + pickerRowH_ + 4.0f * s,
                        pickerListRect_.Width - 51.0f * s, 28.0f * s),
                  A(gfx::T.textFaint), StringAlignmentNear, StringAlignmentCenter);
    }

    // Scroll indicator; also a real drag target (wide invisible gutter).
    ScrollGeo sg = PickerScrollGeometry();
    if (sg.active) {
        float trackX = pickerListRect_.GetRight() - 4.0f * s;
        gfx::FillRound(g, RectF(trackX, sg.trackY, 3.0f * s, sg.trackH), 1.5f * s,
                       A(gfx::Alpha(gfx::T.border, 130)));
        gfx::FillRound(g, RectF(trackX - (pickerScrollDrag_ ? 1.5f : 0.5f) * s, sg.thumbY,
                                (pickerScrollDrag_ ? 5.0f : 4.0f) * s, sg.thumbH),
                       2.0f * s,
                       A(gfx::Alpha(gfx::T.borderHi, pickerScrollDrag_ ? 255 : 220)));
    }

    // Footer: what the action will use, then the two actions.
    gfx::FillRound(g, RectF(pickerPanel_.X + 20.0f * s, pickerPanel_.GetBottom() - 70.0f * s,
                            pickerPanel_.Width - 40.0f * s, 1.0f * s),
                   0.5f * s, A(gfx::T.border, 0.9f));

    std::wstring targetName;
    if (!pickerAtDrives_) targetName = fs::path(pickerDir_).filename().wstring();
    if (pickerSel_ >= 0 && pickerSel_ < (int)pickerEntries_.size() &&
        !pickerEntries_[pickerSel_].up)
        targetName = pickerEntries_[pickerSel_].name;
    if (targetName.empty()) targetName = pickerAtDrives_ ? L"Choose a drive" : pickerDir_;

    float fh = pickerUseRect_.Height;
    gfx::DrawIcon(g, gfx::Icon::Folder,
                  RectF(pickerPanel_.X + 20.0f * s,
                        pickerUseRect_.Y + (fh - 15.0f * s) * 0.5f, 15.0f * s, 15.0f * s),
                  A(gfx::T.textFaint), 1.4f * s);
    float hintX = pickerPanel_.X + 42.0f * s;
    gfx::Text(g, targetName, *fSmall_,
              RectF(hintX, pickerUseRect_.Y, pickerCancelRect_.X - hintX - 12.0f * s, fh),
              A(gfx::T.textDim), StringAlignmentNear, StringAlignmentCenter);

    PaintButtonFace(g, pickerCancelRect_, false, L"Cancel", pickerCancelHover_.value, true,
                    contentA, gfx::Icon::Cross, false);
    bool canUse = PickerCanUse();
    PaintButtonFace(g, pickerUseRect_, true, L"Use folder", pickerUseHover_.value, canUse,
                    contentA * (canUse ? 1.0f : 0.42f), gfx::Icon::Check, true);

    g.Restore(gs);
}

void App::PaintButtonFace(Graphics& g, const RectF& r, bool primary, const std::wstring& label,
                          float hover, bool enabled, float alpha, gfx::Icon icon, bool hasIcon) {
    if (alpha <= 0.002f) return;
    const float s = scale_;
    auto A = [&](gfx::Color c, float mul = 1.0f) {
        return gfx::Alpha(c, (int)std::lround(c.a * alpha * mul));
    };
    float h = enabled ? hover : 0.0f;
    const float radius = 8.0f * s;

    if (primary) {
        gfx::FillRound(g, r, radius, A(gfx::Lerp(gfx::T.ivory, gfx::T.ivoryHi, h)));
        gfx::StrokeRound(g, r, radius, A(gfx::C(255, 255, 255, 26)), 1.0f);
    } else {
        gfx::FillRound(g, r, radius,
                       A(gfx::Lerp(gfx::T.surfaceHi, gfx::T.surfaceAct, h)));
        gfx::StrokeRound(g, r, radius, A(gfx::Lerp(gfx::T.border, gfx::T.borderHi, h)), 1.0f);
    }

    SizeF ts = gfx::Measure(g, label, *fButton_);
    float iconS = 14.0f * s, gap = 6.0f * s;
    float total = (hasIcon ? iconS + gap : 0.0f) + ts.Width;
    float x = r.X + (r.Width - total) * 0.5f;
    float cy = r.Y + r.Height * 0.5f;
    gfx::Color fg = primary ? gfx::T.onIvory : gfx::T.text;
    if (hasIcon)
        gfx::DrawIcon(g, icon, RectF(x, cy - iconS * 0.5f, iconS, iconS), A(fg), 1.6f * s);
    gfx::Text(g, label, *fButton_,
              RectF(x + (hasIcon ? iconS + gap : 0.0f), r.Y, ts.Width + 4.0f, r.Height), A(fg),
              StringAlignmentNear, StringAlignmentCenter);
}

// ── actions ──────────────────────────────────────────────────────────────────

void App::SetFocusIndex(int idx, bool keyboard) {
    focusIndex_ = idx;
    keyboardFocus_ = keyboard;
    folder_.Focus(idx == 0);
    if (idx != 2) version_.Close();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::ActivateFocused() {
    if (focusIndex_ == 1) BrowseFolder();
    else if (focusIndex_ == 2) {
        folder_.Focus(false);
        if (versions_.empty()) StartVersionsFetch(true);
        else version_.Open();
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else {
        StartRun();
    }
}

bool App::FolderIsValid() const {
    std::wstring d = Trim(folder_.Text());
    if (d.empty()) return false;
    std::error_code ec;
    return fs::is_directory(fs::path(d), ec) && !ec;
}

fs::path App::ResolveModsDir(const fs::path& dir) {
    // Accept the game root or the geode folder as well as the mods folder.
    // Writing the .geode into the root would look successful but Geode would
    // never load it.
    std::error_code ec;
    fs::path mods = dir / L"geode" / L"mods";
    if (fs::is_directory(mods, ec) && !ec) return mods;
    ec.clear();
    if (_wcsicmp(dir.filename().c_str(), L"geode") == 0) {
        fs::path inner = dir / L"mods";
        if (fs::is_directory(inner, ec) && !ec) return inner;
    }
    return dir;
}

void App::StartRun() {
    if (running_) return;

    std::wstring dir = Trim(folder_.Text());
    if (dir.empty()) {
        folderValid_ = false;
        ShowError(L"No folder selected",
                  L"Choose the Geometry Dash installation folder, then try again.", false);
        return;
    }
    std::error_code ec;
    if (!fs::is_directory(fs::path(dir), ec) || ec) {
        folderValid_ = false;
        ShowError(L"Folder not found",
                  L"The selected path does not exist:\n" + dir, false);
        return;
    }
    folderValid_ = true;
    if (versions_.empty() || versionIndex_ < 0 || versionIndex_ >= (int)versions_.size()) {
        const bool wasOffline = versionsFailed_;
        StartVersionsFetch(true);
        if (wasOffline)
            ShowError(L"Build list unavailable",
                      L"The build service could not be reached. Retrying in the "
                      L"background \u2014 check your connection and try again.", false);
        else
            ShowError(L"Version unavailable",
                      L"The version list is still loading. Wait a moment, then try again.",
                      false);
        return;
    }

    stage_ = Stage::Running;
    running_ = true;
    progress_ = 0;
    progressShown_.Set(0.0f);
    stageText_ = L"PREPARING";
    modalOpen_ = false;
    modalClosing_ = false;
    modalAnim_.Set(0.0f);
    modalSpring_.Set(0.0f);
    modalDelay_ = -1.0f;
    modalLinger_ = -1.0f;
    modalWarn_ = false;
    modalPressed_ = 0;
    focusIndex_ = -1;
    keyboardFocus_ = false;
    folder_.Focus(false);
    version_.Close();
    InvalidateRect(hwnd_, nullptr, FALSE);

    std::string name = versions_[versionIndex_];
    auto data = versionData_;
    fs::path outDir = ResolveModsDir(fs::path(dir));
    HWND hwnd = hwnd_;
    auto last = std::make_shared<std::atomic<int>>(-1);

    std::thread([hwnd, name, data, outDir, last] {
        CrackResult r = CrackVersion(
            name, data, outDir,
            [hwnd, last](int pct, const std::wstring& stage) {
                int prev = last->exchange(pct);
                if (prev != pct && IsWindow(hwnd))
                    PostMessageW(hwnd, WM_APP_PROGRESS, (WPARAM)pct,
                                 (LPARAM) new std::wstring(stage));
            });
        if (IsWindow(hwnd))
            PostMessageW(hwnd, WM_APP_DONE, 0, (LPARAM) new CrackResult(std::move(r)));
    }).detach();
}

void App::BrowseFolder() { OpenPicker(); }

float App::IntroReveal() const {
    if (!intro_) return 1.0f;
    if (!introRevealing_) return 0.0f;
    return gfx::Clamp01((t_ - introOffset_) / 0.95f);
}

bool App::IntroBlocking() const {
    return intro_ && IntroReveal() < 0.45f;
}

void App::StartVersionsFetch(bool force) {
    if (versionsLoading_) return;
    if (versionsStarted_ && !force) return;
    versionsStarted_ = true;
    versionsLoading_ = true;
    versionsFailed_ = false;
    versionsRetryAt_ = -1.0f;
    version_.SetEmptyState(L"Fetching builds", true);
    HWND hwnd = hwnd_;
    std::thread([hwnd] {
        auto p = std::make_unique<VersionsPayload>(FetchVersions());
        if (IsWindow(hwnd) &&
            PostMessageW(hwnd, WM_APP_VERSIONS, 0, (LPARAM)p.get()))
            p.release();
    }).detach();
}

void App::WarmPicker(const fs::path& dir) {
    if (warmStarted_) return;
    if (dir.empty()) {
        introWarmDone_ = true;
        return;
    }
    warmStarted_ = true;
    HWND hwnd = hwnd_;
    std::thread([hwnd, dir] {
        auto p = std::make_unique<PickerListPayload>();
        p->dir = dir;
        App::EnumerateDirs(dir, p->entries, nullptr, 0, &p->error);
        if (IsWindow(hwnd) &&
            PostMessageW(hwnd, WM_APP_PICKER_WARM, 0, (LPARAM)p.get()))
            p.release();
    }).detach();
}

void App::OpenPicker() {
    if (pickerOpen_) return;
    pickerOpen_ = true;
    pickerClosing_ = false;
    pickerT_ = 0.0f;
    pickerPressed_ = 0;
    pickerAge_ = 0.0f;
    pickerSel_ = -1;
    pickerHover_ = -1;
    pickerType_.clear();
    pickerTypeAt_ = -1.0f;
    folder_.Focus(false);
    version_.Close();
    focusIndex_ = 1;

    std::error_code ec;
    fs::path start = Trim(folder_.Text());
    // A validated path only needs one stat; otherwise walk up to a folder that
    // exists so the browser never opens on nothing.
    bool startOk =
        !start.empty() && (!folderValid_ || (fs::is_directory(start, ec) && !ec));
    ec.clear();
    if (!startOk) {
        while (!start.empty() && (!fs::is_directory(start, ec) || ec)) {
            ec.clear();
            fs::path parent = start.parent_path();
            if (parent.empty() || parent == start) { start.clear(); break; }
            start = parent;
        }
    }
    if (start.empty()) {
        start = fs::path(GetEnvW(L"USERPROFILE"));
        if (start.empty() || !fs::is_directory(start, ec) || ec) start = fs::path(L"C:\\");
    }

    // A folder enumerated during the startup intro opens with no worker and
    // no loading frame at all.
    const bool warmed =
        pickerWarmReady_ && lstrcmpiW(start.c_str(), pickerWarmDir_.c_str()) == 0;
    if (warmed) {
        pickerDir_ = start.wstring();
        pickerAtDrives_ = false;
        pickerLoading_ = false;
        pickerLoadError_ = pickerWarmError_;
        pickerLoadAge_ = 0.0f;
        pickerEntries_ = std::move(pickerWarmEntries_);
        pickerWarmEntries_.clear();
        pickerWarmReady_ = false;
        pickerWarmError_ = false;
        pickerSel_ = -1;
        pickerHover_ = -1;
        pickerScroll_ = pickerScrollTarget_ = 0.0f;
        ++pickerLoadGen_;  // any older payload is stale now
    } else {
        PickerLoadDir(start);
    }
    LayoutPicker();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::ClosePicker() {
    if (!pickerOpen_ || pickerClosing_) return;
    if (pickerScrollDrag_) {
        pickerScrollDrag_ = false;
        ReleaseCapture();
    }
    // Let the sheet fall away on the same clock instead of vanishing between
    // frames. Interaction stops here; only the exit animation remains.
    pickerClosing_ = true;
    pickerPressed_ = 0;
    // Stop an in-flight enumeration; its result would be discarded anyway,
    // and a huge or network folder should not keep a worker busy after close.
    pickerGenGuard_->store(++pickerLoadGen_, std::memory_order_relaxed);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::LayoutPicker() {
    const float s = scale_;
    const float w = 568.0f * s, h = 396.0f * s;
    pickerPanel_ = RectF((width_ - w) * 0.5f, (height_ - h) * 0.5f, w, h);
    pickerCloseRect_ = RectF(pickerPanel_.GetRight() - 20.0f * s - 30.0f * s,
                             pickerPanel_.Y + 12.0f * s, 30.0f * s, 30.0f * s);
    pickerPathRect_ = RectF(pickerPanel_.X + 20.0f * s, pickerPanel_.Y + 46.0f * s,
                            pickerPanel_.Width - 40.0f * s, 40.0f * s);
    pickerUpRect_ = RectF(pickerPathRect_.X, pickerPathRect_.Y, 40.0f * s, 40.0f * s);
    pickerListRect_ = RectF(pickerPanel_.X + 14.0f * s, pickerPanel_.Y + 98.0f * s,
                            pickerPanel_.Width - 28.0f * s, 218.0f * s);
    pickerRowH_ = 36.0f * s;
    pickerUseRect_ = RectF(pickerPanel_.GetRight() - 20.0f * s - 138.0f * s,
                           pickerPanel_.GetBottom() - 20.0f * s - 38.0f * s, 138.0f * s,
                           38.0f * s);
    pickerCancelRect_ = RectF(pickerUseRect_.X - 8.0f * s - 84.0f * s, pickerUseRect_.Y,
                              84.0f * s, 38.0f * s);
}

void App::EnumerateDirs(const fs::path& dir, std::vector<PickerEntry>& out,
                        const std::atomic<int>* guard, int expected, bool* errorOut) {
    out.clear();
    if (errorOut) *errorOut = false;
    out.reserve(256);

    fs::path parent = dir.parent_path();
    if (dir.has_parent_path() && !parent.empty() && parent != dir)
        out.push_back({L"Up one level", parent, true, false});

    // FindFirstFileW rather than std::filesystem: a dangling junction anywhere in
    // the folder can make the iterator abort with an error before the rest is read.
    WIN32_FIND_DATAW fd{};
    std::wstring pattern = (dir / L"*").wstring();
    HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd,
                                FindExSearchNameMatch, nullptr,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) h = FindFirstFileW(pattern.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        size_t firstDir = out.size();
        int scanned = 0;
        do {
            // Bail out quickly once a newer navigation has superseded this one.
            if (guard && (++scanned & 127) == 0 &&
                guard->load(std::memory_order_relaxed) != expected) {
                out.clear();
                FindClose(h);
                return;
            }
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
            std::wstring name = fd.cFileName;
            if (name.empty() || name[0] == L'.') continue;
            out.push_back({name, dir / name, false, false});
        } while (FindNextFileW(h, &fd));
        FindClose(h);

        std::sort(out.begin() + firstDir, out.end(),
                  [](const PickerEntry& a, const PickerEntry& b) {
                      return lstrcmpiW(a.name.c_str(), b.name.c_str()) < 0;
                  });
    } else {
        // An empty folder reports "file not found"; anything else means the
        // folder is there but unreadable (permissions, dead mapping, …). The
        // picker says which one it is instead of claiming there are no folders.
        const DWORD e = GetLastError();
        if (errorOut && e != ERROR_FILE_NOT_FOUND && e != ERROR_NO_MORE_FILES)
            *errorOut = true;
    }
}

void App::EnumerateDrives(std::vector<PickerEntry>& out) {
    out.clear();
    DWORD drives = GetLogicalDrives();
    for (wchar_t c = L'A'; c <= L'Z'; ++c) {
        if (!(drives & (1u << (c - L'A')))) continue;
        std::wstring root;
        root += c;
        root += L":\\";
        UINT type = GetDriveTypeW(root.c_str());
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_REMOTE) continue;

        std::wstring name;
        if (type == DRIVE_FIXED) {
            // Labels are only queried on fixed volumes; probing empty removable
            // bays or dead network mappings can block for seconds.
            wchar_t label[64] = {};
            if (GetVolumeInformationW(root.c_str(), label, 64, nullptr, nullptr, nullptr,
                                      nullptr, 0) &&
                label[0])
                name = std::wstring(label) + L" (" + c + L":)";
        }
        if (name.empty()) {
            const wchar_t* kind = type == DRIVE_REMOTE ? L"Network "
                                : type == DRIVE_REMOVABLE ? L"Removable "
                                                          : L"Drive ";
            name = kind;
            name += L"(";
            name += c;
            name += L":)";
        }
        out.push_back({name, fs::path(root), false, true});
    }
}

const App::PickerCacheEntry* App::PickerCacheFind(const std::wstring& dir) const {
    if (dir.empty()) return nullptr;
    for (const auto& e : pickerCache_)
        if (lstrcmpiW(e.dir.c_str(), dir.c_str()) == 0) return &e;
    return nullptr;
}

void App::PickerCachePut(const std::wstring& dir, const std::vector<PickerEntry>& entries,
                         bool error) {
    if (dir.empty() || entries.size() > kPickerCacheEntriesMax) return;
    for (auto it = pickerCache_.begin(); it != pickerCache_.end(); ++it) {
        if (lstrcmpiW(it->dir.c_str(), dir.c_str()) == 0) {
            it->entries = entries;
            it->error = error;
            PickerCacheEntry moved = std::move(*it);
            pickerCache_.erase(it);
            pickerCache_.insert(pickerCache_.begin(), std::move(moved));
            return;
        }
    }
    PickerCacheEntry e;
    e.dir = dir;
    e.entries = entries;
    e.error = error;
    pickerCache_.insert(pickerCache_.begin(), std::move(e));
    if (pickerCache_.size() > kPickerCacheMax) pickerCache_.pop_back();
}

void App::UpdatePickerPointer(POINT p) {
    if (!pickerOpen_) {
        pickerHover_ = -1;
        pickerCloseHover_.target = 0.0f;
        pickerUpHover_.target = 0.0f;
        pickerUseHover_.target = 0.0f;
        pickerCancelHover_.target = 0.0f;
        return;
    }
    pickerHover_ = PickerRowAt(p);
    pickerCloseHover_.target = InRect(pickerCloseRect_, p) ? 1.0f : 0.0f;
    pickerUpHover_.target =
        (!pickerAtDrives_ && InRect(pickerUpRect_, p)) ? 1.0f : 0.0f;
    pickerUseHover_.target =
        (PickerCanUse() && InRect(pickerUseRect_, p)) ? 1.0f : 0.0f;
    pickerCancelHover_.target = InRect(pickerCancelRect_, p) ? 1.0f : 0.0f;
}

void App::PickerLoadDir(const fs::path& dir) {
    const std::wstring key = dir.wstring();

    // A revisit is served from the small recent-folder cache: no worker, no
    // loading frame, and the list appears in the same frame as the path strip.
    if (const PickerCacheEntry* hit = PickerCacheFind(key)) {
        ++pickerLoadGen_;
        pickerGenGuard_->store(pickerLoadGen_, std::memory_order_relaxed);
        pickerDir_ = hit->dir;
        pickerAtDrives_ = false;
        pickerLoading_ = false;
        pickerLoadError_ = hit->error;
        pickerLoadAge_ = 0.0f;
        pickerEntries_ = hit->entries;
        pickerSel_ = -1;
        pickerHover_ = -1;
        pickerType_.clear();
        pickerTypeAt_ = -1.0f;
        pickerScroll_ = pickerScrollTarget_ = 0.0f;
        return;
    }

    pickerDir_ = key;
    pickerAtDrives_ = false;
    pickerLoading_ = true;
    pickerLoadError_ = false;
    pickerLoadAge_ = 0.0f;
    pickerEntries_.clear();
    pickerSel_ = -1;
    pickerHover_ = -1;
    pickerType_.clear();
    pickerTypeAt_ = -1.0f;
    pickerScroll_ = pickerScrollTarget_ = 0.0f;

    // Enumerate off the UI thread. Local folders usually answer before the next
    // frame, but huge or network folders can no longer stall hover or input.
    const int gen = ++pickerLoadGen_;
    pickerGenGuard_->store(gen, std::memory_order_relaxed);
    HWND hwnd = hwnd_;
    auto guard = pickerGenGuard_;
    std::thread([hwnd, dir, gen, guard] {
        auto payload = std::make_unique<PickerListPayload>();
        payload->generation = gen;
        payload->dir = dir;
        App::EnumerateDirs(dir, payload->entries, guard.get(), gen, &payload->error);
        if (IsWindow(hwnd) &&
            PostMessageW(hwnd, WM_APP_PICKER, 0, (LPARAM)payload.get()))
            payload.release();
    }).detach();
}

void App::PickerLoadDrives() {
    pickerDir_.clear();
    pickerAtDrives_ = true;
    pickerLoading_ = true;
    pickerLoadError_ = false;
    pickerLoadAge_ = 0.0f;
    pickerEntries_.clear();
    pickerSel_ = -1;
    pickerHover_ = -1;
    pickerType_.clear();
    pickerTypeAt_ = -1.0f;
    pickerScroll_ = pickerScrollTarget_ = 0.0f;

    const int gen = ++pickerLoadGen_;
    pickerGenGuard_->store(gen, std::memory_order_relaxed);
    HWND hwnd = hwnd_;
    std::thread([hwnd, gen] {
        auto payload = std::make_unique<PickerListPayload>();
        payload->generation = gen;
        payload->drives = true;
        App::EnumerateDrives(payload->entries);
        if (IsWindow(hwnd) &&
            PostMessageW(hwnd, WM_APP_PICKER, 0, (LPARAM)payload.get()))
            payload.release();
    }).detach();
}

void App::PickerGoUp() {
    if (pickerAtDrives_ || pickerClosing_) return;
    fs::path p(pickerDir_);
    fs::path parent = p.parent_path();
    if (!p.has_parent_path() || parent.empty() || parent == p) PickerLoadDrives();
    else PickerLoadDir(parent);
}

void App::PickerEnter(int index) {
    if (index < 0 || index >= (int)pickerEntries_.size()) return;
    const PickerEntry& e = pickerEntries_[index];
    if (e.up) {
        PickerGoUp();
    } else {
        // Copy first: PickerLoadDir clears pickerEntries_, which owns e.path.
        fs::path target = e.path;
        PickerLoadDir(target);
    }
}

void App::PickerConfirm() {
    if (!pickerOpen_ || pickerClosing_ || !PickerCanUse()) return;
    fs::path target;
    if (!pickerAtDrives_) target = fs::path(pickerDir_);
    if (pickerSel_ >= 0 && pickerSel_ < (int)pickerEntries_.size()) {
        const PickerEntry& e = pickerEntries_[pickerSel_];
        if (!e.up) target = e.path;
    }
    if (target.empty()) return;

    std::error_code ec;
    if (!fs::is_directory(target, ec) || ec) return;

    folder_.SetText(target.wstring());
    detected_ = true;
    folderValid_ = true;
    if (stage_ == Stage::Success || stage_ == Stage::Error) {
        stage_ = Stage::Ready;
        stageText_ = L"READY";
        progress_ = 0;
        progressShown_.Set(0.0f);
    }
    ClosePicker();
}

int App::PickerRowAt(POINT p) const {
    if (!InRect(pickerListRect_, p)) return -1;
    if (PickerScrollGeometry().active &&
        (float)p.x >= pickerListRect_.GetRight() - 13.0f * scale_)
        return -1;
    float y = (float)p.y - pickerListRect_.Y + pickerScroll_;
    int idx = (int)(y / pickerRowH_);
    if (idx < 0 || idx >= (int)pickerEntries_.size()) return -1;
    return idx;
}

App::ScrollGeo App::PickerScrollGeometry() const {
    ScrollGeo g;
    float contentH = (float)pickerEntries_.size() * pickerRowH_;
    if (contentH <= pickerListRect_.Height + 1.0f) return g;
    g.active = true;
    g.trackY = pickerListRect_.Y + 4.0f * scale_;
    g.trackH = pickerListRect_.Height - 8.0f * scale_;
    g.thumbH = std::max(26.0f * scale_, g.trackH * pickerListRect_.Height / contentH);
    float maxScroll = contentH - pickerListRect_.Height;
    float t = maxScroll > 0.0f ? pickerScroll_ / maxScroll : 0.0f;
    g.thumbY = g.trackY + (g.trackH - g.thumbH) * gfx::Clamp01(t);
    return g;
}

void App::PickerScrollDragTo(int y) {
    ScrollGeo g = PickerScrollGeometry();
    if (!g.active) return;
    float span = g.trackH - g.thumbH;
    float t = span > 0.0f ? ((float)y - pickerScrollGrab_ - g.trackY) / span : 0.0f;
    float contentH = (float)pickerEntries_.size() * pickerRowH_;
    float maxScroll = std::max(0.0f, contentH - pickerListRect_.Height);
    pickerScroll_ = pickerScrollTarget_ = gfx::Clamp01(t) * maxScroll;
    pickerHover_ = -1;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool App::PickerCanUse() const {
    if (pickerLoadError_) return false;
    if (!pickerAtDrives_) return true;
    return pickerSel_ >= 0 && pickerSel_ < (int)pickerEntries_.size() &&
           !pickerEntries_[pickerSel_].up;
}

void App::PickerEnsureVisible() {
    if (pickerSel_ < 0) return;
    float top = (float)pickerSel_ * pickerRowH_;
    float bottom = top + pickerRowH_;
    float view = pickerListRect_.Height;
    float maxScroll = std::max(0.0f, (float)pickerEntries_.size() * pickerRowH_ - view);
    if (top < pickerScrollTarget_) pickerScrollTarget_ = top;
    if (bottom > pickerScrollTarget_ + view) pickerScrollTarget_ = bottom - view;
    pickerScrollTarget_ = std::max(0.0f, std::min(pickerScrollTarget_, maxScroll));
}

void App::PickerTypeAhead(wchar_t ch) {
    if (ch < 0x20) return;
    if (pickerAge_ - pickerTypeAt_ > 0.9f) pickerType_.clear();
    pickerTypeAt_ = pickerAge_;
    pickerType_.push_back((wchar_t)std::towlower(ch));

    const int n = (int)pickerEntries_.size();
    if (n == 0) return;

    // Repeating one letter cycles through the entries that start with it;
    // a longer, distinct prefix narrows the search instead.
    bool cycling = pickerType_.size() > 1;
    for (size_t i = 1; i < pickerType_.size() && cycling; ++i)
        if (pickerType_[i] != pickerType_[0]) cycling = false;

    const std::wstring needle =
        cycling ? std::wstring(1, pickerType_[0]) : pickerType_;
    int start = (cycling && pickerSel_ >= 0) ? pickerSel_ + 1 : 0;

    for (int k = 0; k < n; ++k) {
        const int i = (start + k) % n;
        const PickerEntry& e = pickerEntries_[i];
        if (e.up || e.name.size() < needle.size()) continue;
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if ((wchar_t)std::towlower(e.name[j]) != needle[j]) {
                match = false;
                break;
            }
        }
        if (match) {
            pickerSel_ = i;
            PickerEnsureVisible();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    }
}

void App::ShowError(const std::wstring& title, const std::wstring& detail,
                    bool fault) {
    // Preflight notices (no folder, empty build list) are not patch failures;
    // they must not leave the instrument reading FAULT after nothing ran.
    stage_ = fault ? Stage::Error : Stage::Ready;
    stageText_ = fault ? L"FAILED" : L"READY";
    progress_ = 0;
    progressShown_.Set(0.0f);
    modalSuccess_ = false;
    modalWarn_ = false;
    modalTitle_ = title;
    modalDetail_ = detail;
    modalPath_.clear();
    modalOpen_ = true;
    modalClosing_ = false;
    modalDelay_ = -1.0f;
    modalLinger_ = kToastLinger;
    modalPressed_ = 0;
    modalAnim_.Set(0.0f);
    modalReveal_.Set(0.0f);
    modalSpring_.Set(0.0f);
    modalAnim_.target = 1.0f;
    if (pickerOpen_) ClosePicker();
    version_.Close();
    folder_.Focus(false);
    focusIndex_ = -1;
    keyboardFocus_ = false;
    LayoutModal();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::CloseModal() {
    if (!modalOpen_) return;
    modalOpen_ = false;
    modalClosing_ = true;
    modalPressed_ = 0;
    modalLinger_ = -1.0f;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::OpenOutput() {
    if (!modalPath_.empty()) {
        std::wstring args = L"/select,\"" + modalPath_ + L"\"";
        ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        return;
    }
    std::wstring dir = Trim(folder_.Text());
    if (!dir.empty())
        ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ── window procedure ─────────────────────────────────────────────────────────

LRESULT CALLBACK App::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    App* self = (App*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (msg == WM_NCCREATE) {
        auto cs = (CREATESTRUCTW*)lp;
        self = (App*)cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
        if (self) self->hwnd_ = hwnd;
    }
    if (self) return self->Handle(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT App::Handle(UINT msg, WPARAM wp, LPARAM lp) {
    // The intro owns the window until the aperture is mostly open. Input that
    // would otherwise hit invisible controls is simply dropped.
    if (IntroBlocking()) {
        switch (msg) {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MOUSEMOVE:
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_CHAR:
            return 0;
        default:
            break;
        }
    }

    switch (msg) {
    case WM_NCCALCSIZE:
        if (wp == TRUE) return 0;
        break;

    case WM_NCACTIVATE:
        return TRUE;

    case WM_NCHITTEST: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        POINT c = p;
        ScreenToClient(hwnd_, &c);
        if (InRect(closeRect_, c) || InRect(minRect_, c)) return HTCLIENT;
        if (c.y >= 0 && c.y < titleBar_.GetBottom()) return HTCAPTION;
        return HTCLIENT;
    }

    case WM_NCLBUTTONDBLCLK:
        return 0;

    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_MAXIMIZE) return 0;
        break;

    case WM_GETMINMAXINFO: {
        auto mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize = {(LONG)S(800), (LONG)S(500)};
        mm->ptMaxTrackSize = {(LONG)S(1600), (LONG)S(1000)};
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        if (width_ > 0 && height_ > 0) Render(dc);
        EndPaint(hwnd_, &ps);
        return 0;
    }

    case WM_SIZE: {
        width_ = (float)LOWORD(lp);
        height_ = (float)HIWORD(lp);
        if (width_ > 0 && height_ > 0) {
            Layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    }

    case WM_DPICHANGED: {
        scale_ = (float)HIWORD(wp) / 96.0f;
        RECT* r = (RECT*)lp;
        SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        RebuildFonts();
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        width_ = (float)rc.right;
        height_ = (float)rc.bottom;
        Layout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_TIMER: {
        if (wp != 1) break;
        Frame();
        return 0;
    }

    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            if (IntroBlocking()) {
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                return TRUE;
            }
            POINT p{};
            GetCursorPos(&p);
            ScreenToClient(hwnd_, &p);
            if (pickerOpen_) {
                ScrollGeo sg = PickerScrollGeometry();
                bool gutter = sg.active && InRect(pickerListRect_, p) &&
                              (float)p.x >= pickerListRect_.GetRight() - 13.0f * scale_;
                bool hand = !pickerClosing_ &&
                            (InRect(pickerCloseRect_, p) || InRect(pickerUseRect_, p) ||
                             InRect(pickerCancelRect_, p) ||
                             (!pickerAtDrives_ && InRect(pickerUpRect_, p)) ||
                             PickerRowAt(p) >= 0 || gutter);
                // Always set both states; otherwise the hand sticks after
                // leaving a row and the picker feels unresponsive.
                SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            if (modalOpen_ && !modalClosing_ &&
                (InRect(modalPrimary_, p) || InRect(modalCloseRect_, p))) {
                // The card is a notification, not a gate: only its own action
                // and close affordance take the pointer.
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            if (version_.IsOpen()) {
                // The open menu owns the pointer: items get a hand, everything
                // behind it stays an arrow. No I-beam over the path field.
                UiContext ctx = MakeContext(0.0f);
                bool hand = version_.HitTestItem(p, ctx) >= 0;
                SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            if (InRect(folderRect_, p)) {
                SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
                return TRUE;
            }
            bool hand = InRect(browseRect_, p) || InRect(runRect_, p) || InRect(versionRect_, p) ||
                        InRect(minRect_, p) || InRect(closeRect_, p);
            if (hand) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
        }
        break;

    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        const bool dbl = (msg == WM_LBUTTONDBLCLK);
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (pickerOpen_) {
            if (pickerClosing_) {
                // While the sheet falls away, a click on Browse catches it and
                // brings it back instead of waiting out the exit.
                if (InRect(browseRect_, p)) {
                    pickerClosing_ = false;
                    pickerPressed_ = 0;
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            // The panel is modal. Clicks inside register immediately; a click
            // outside dismisses it, except during the short window in which it
            // was opened (that click is the second half of the opening press).
            if (!InRect(pickerPanel_, p)) {
                if (pickerAge_ > 0.30f) ClosePicker();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            pickerPressed_ = 0;
            if (InRect(pickerCloseRect_, p)) pickerPressed_ = 1;
            else if (!pickerAtDrives_ && InRect(pickerUpRect_, p)) pickerPressed_ = 2;
            else if (InRect(pickerUseRect_, p)) pickerPressed_ = 3;
            else if (InRect(pickerCancelRect_, p)) pickerPressed_ = 4;
            else {
                ScrollGeo sg = PickerScrollGeometry();
                bool gutter = sg.active && InRect(pickerListRect_, p) &&
                              (float)p.x >= pickerListRect_.GetRight() - 13.0f * scale_;
                if (gutter) {
                    pickerScrollDrag_ = true;
                    bool onThumb = (float)p.y >= sg.thumbY &&
                                   (float)p.y <= sg.thumbY + sg.thumbH;
                    pickerScrollGrab_ = onThumb ? (float)p.y - sg.thumbY
                                                : sg.thumbH * 0.5f;
                    SetCapture(hwnd_);
                    PickerScrollDragTo(p.y);
                } else {
                    int row = PickerRowAt(p);
                    if (row >= 0) {
                        bool again = (row == pickerSel_);
                        pickerSel_ = row;
                        PickerEnsureVisible();
                        // One click selects; clicking the selected row again
                        // enters it. Double-click still works as expected.
                        if (dbl || again) PickerEnter(row);
                    }
                }
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (modalOpen_ && !modalClosing_ &&
            (InRect(modalPrimary_, p) || InRect(modalCloseRect_, p))) {
            modalPressed_ = InRect(modalPrimary_, p) ? 1 : 2;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        UiContext ctx = MakeContext(0.016f);
        // An empty build field is a retry affordance rather than a dropdown
        // that opens onto nothing.
        if (versions_.empty() && InRect(versionRect_, p)) {
            StartVersionsFetch(true);
            focusIndex_ = 2;
            keyboardFocus_ = false;
            folder_.Focus(false);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        // A fast second click arrives as WM_LBUTTONDBLCLK. Treat it as a
        // fresh press so dropdown steps and buttons keep up with the user
        // instead of swallowing every other click.
        const bool menuWasOpen = version_.IsOpen();
        if (version_.HandleMessage(dbl ? WM_LBUTTONDOWN : msg, wp, lp, ctx)) {
            if (InRect(versionRect_, p) || version_.IsOpen() || menuWasOpen) {
                focusIndex_ = 2;
                keyboardFocus_ = false;
                folder_.Focus(false);
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (menuWasOpen) {
            // A click outside the open menu dismisses it without activating
            // whatever sits behind it (the menu's panel overlaps the path field).
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (folder_.HandleMessage(msg, wp, lp, ctx)) {
            focusIndex_ = 0;
            keyboardFocus_ = false;
            folderDirty_ = true;
            return 0;
        }

        folder_.Focus(false);
        focusIndex_ = -1;
        keyboardFocus_ = false;
        if (InRect(browseRect_, p)) {
            pressed_ = 1;
            focusIndex_ = 1;
        } else if (InRect(runRect_, p)) {
            pressed_ = 2;
            focusIndex_ = 3;
        } else if (InRect(minRect_, p)) {
            pressed_ = 3;
        } else if (InRect(closeRect_, p)) {
            pressed_ = 4;
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_LBUTTONUP: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (pickerOpen_) {
            if (pickerScrollDrag_) {
                pickerScrollDrag_ = false;
                ReleaseCapture();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            int pr = pickerPressed_;
            pickerPressed_ = 0;
            if (pr == 1 && InRect(pickerCloseRect_, p)) ClosePicker();
            else if (pr == 2 && !pickerAtDrives_ && InRect(pickerUpRect_, p)) PickerGoUp();
            else if (pr == 3 && InRect(pickerUseRect_, p)) PickerConfirm();
            else if (pr == 4 && InRect(pickerCancelRect_, p)) ClosePicker();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (modalPressed_ != 0) {
            const int pressed = modalPressed_;
            modalPressed_ = 0;
            if (modalOpen_ && !modalClosing_) {
                if (pressed == 1 && InRect(modalPrimary_, p)) {
                    if (modalSuccess_) {
                        OpenOutput();
                        CloseModal();
                    } else {
                        CloseModal();
                        BrowseFolder();
                    }
                } else if (pressed == 2 && InRect(modalCloseRect_, p)) {
                    CloseModal();
                }
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        if (folder_.HandleMessage(msg, wp, lp, MakeContext(0.016f))) {
            folderDirty_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (version_.IsOpen()) {
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        int pressed = pressed_;
        pressed_ = 0;
        if (pressed == 1 && InRect(browseRect_, p)) BrowseFolder();
        else if (pressed == 2 && InRect(runRect_, p)) StartRun();
        else if (pressed == 3 && InRect(minRect_, p)) ShowWindow(hwnd_, SW_MINIMIZE);
        else if (pressed == 4 && InRect(closeRect_, p)) DestroyWindow(hwnd_);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_MOUSEMOVE:
        if (pickerOpen_) {
            if (pickerScrollDrag_) {
                PickerScrollDragTo(GET_Y_LPARAM(lp));
            } else {
                // Update the row now instead of waiting for the next frame
                // clock; this is what makes the list track the pointer.
                POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                UpdatePickerPointer(p);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        if (version_.IsOpen()) return 0;
        if (folder_.HandleMessage(msg, wp, lp, MakeContext(0.016f))) {
            folderDirty_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        return 0;

    case WM_MOUSEWHEEL:
        if (pickerOpen_) {
            if (pickerClosing_) return 0;
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            float maxScroll = std::max(0.0f, (float)pickerEntries_.size() * pickerRowH_ -
                                                pickerListRect_.Height);
            pickerScrollTarget_ -= (float)delta / 120.0f * pickerRowH_ * 4.0f;
            pickerScrollTarget_ = std::max(0.0f, std::min(pickerScrollTarget_, maxScroll));
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (version_.HandleMessage(msg, wp, lp, MakeContext(0.016f))) {
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        return 0;

    case WM_KEYDOWN: {
        if (pickerOpen_) {
            if (pickerClosing_) return 0;
            int n = (int)pickerEntries_.size();
            switch (wp) {
            case VK_ESCAPE:
                ClosePicker();
                break;
            case VK_UP:
                if (n > 0) {
                    pickerSel_ = pickerSel_ <= 0 ? 0 : pickerSel_ - 1;
                    PickerEnsureVisible();
                }
                break;
            case VK_DOWN:
                if (n > 0) {
                    pickerSel_ = pickerSel_ < 0 ? 0 : std::min(n - 1, pickerSel_ + 1);
                    PickerEnsureVisible();
                }
                break;
            case VK_HOME:
                if (n > 0) { pickerSel_ = 0; PickerEnsureVisible(); }
                break;
            case VK_END:
                if (n > 0) { pickerSel_ = n - 1; PickerEnsureVisible(); }
                break;
            case VK_PRIOR:
            case VK_NEXT: {
                float view = pickerListRect_.Height;
                float maxScroll = std::max(0.0f, (float)n * pickerRowH_ - view);
                pickerScrollTarget_ += (wp == VK_PRIOR ? -view : view);
                pickerScrollTarget_ = std::max(0.0f, std::min(pickerScrollTarget_, maxScroll));
                break;
            }
            case VK_RETURN:
                if (pickerSel_ >= 0) PickerEnter(pickerSel_);
                else PickerConfirm();
                break;
            case VK_BACK:
                PickerGoUp();
                break;
            default:
                break;
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (modalOpen_ && !modalClosing_ && wp == VK_ESCAPE) {
            CloseModal();
            return 0;
        }
        UiContext ctx = MakeContext(0.016f);
        if (version_.HandleMessage(msg, wp, lp, ctx)) {
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (folder_.HandleMessage(msg, wp, lp, ctx)) {
            folderDirty_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        switch (wp) {
        case VK_TAB: {
            int idx;
            if (focusIndex_ < 0) idx = shift ? 3 : 0;
            else idx = (focusIndex_ + (shift ? 3 : 1)) % 4;
            SetFocusIndex(idx, true);
            return 0;
        }
        case VK_RETURN:
            ActivateFocused();
            return 0;
        case VK_LEFT:
            if (focusIndex_ == 2 && !version_.IsOpen()) {
                version_.Step(-1);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case VK_RIGHT:
            if (focusIndex_ == 2 && !version_.IsOpen()) {
                version_.Step(1);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case VK_SPACE:
            if (focusIndex_ == 1 || focusIndex_ == 2 || focusIndex_ == 3) ActivateFocused();
            return 0;
        case VK_ESCAPE:
            if (version_.IsOpen()) version_.Close();
            else SetFocusIndex(-1, false);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        default:
            break;
        }
        break;
    }

    case WM_CHAR:
        if (pickerOpen_) {
            if (!pickerClosing_) PickerTypeAhead((wchar_t)wp);
            return 0;
        }
        if (version_.IsOpen()) return 0;
        if (folder_.HandleMessage(msg, wp, lp, MakeContext(0.016f))) {
            folderDirty_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_ACTIVATE: {
        bool active = LOWORD(wp) != WA_INACTIVE;
        if (active != active_) {
            active_ = active;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        if (!active) {
            version_.Close();
            folder_.Focus(false);
            keyboardFocus_ = false;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    }

    case WM_APP_VERSIONS: {
        std::unique_ptr<VersionsPayload> p((VersionsPayload*)lp);
        introVersionsDone_ = true;
        versionsLoading_ = false;
        if (p && !p->versions.empty()) {
            versions_ = p->versions;
            versionData_ = p->map;
            std::vector<std::wstring> items;
            items.reserve(versions_.size());
            for (const auto& v : versions_) items.push_back(Utf8ToWide(v));
            version_.SetItems(std::move(items));
            version_.SetSelected(0);
            versionIndex_ = 0;
            versionsFailed_ = false;
            versionsAttempts_ = 0;
            versionsRetryAt_ = -1.0f;
        } else {
            // Keep the failure legible: the field becomes a retry control and
            // the next attempt is scheduled with a gentle backoff.
            versionsFailed_ = true;
            ++versionsAttempts_;
            const int step = std::min(versionsAttempts_, 3);
            versionsRetryAt_ = t_ + 3.0f * (float)(1 << (step - 1));
            version_.SetEmptyState(L"Retry build list", false);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_APP_FOLDER: {
        std::unique_ptr<std::wstring> p((std::wstring*)lp);
        introFolderDone_ = true;
        detected_ = true;
        if (p && !p->empty() && folder_.Text().empty()) folder_.SetText(*p);
        folderValid_ = FolderIsValid();
        {
            // Only pre-read a folder we actually detected. Warming an arbitrary
            // home directory walked thousands of entries the picker might never
            // open; the on-demand load now does that work (and is cancellable)
            // if the user really browses there.
            std::error_code ec;
            std::wstring warmPath = Trim(folder_.Text());
            if (!warmPath.empty() && fs::is_directory(warmPath, ec) && !ec)
                WarmPicker(fs::path(warmPath));
            else
                introWarmDone_ = true;
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_APP_PROGRESS: {
        std::unique_ptr<std::wstring> p((std::wstring*)lp);
        progress_ = (int)wp;
        if (p && !p->empty()) stageText_ = *p;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_APP_PICKER: {
        std::unique_ptr<PickerListPayload> p((PickerListPayload*)lp);
        if (!p || !pickerOpen_ || p->generation != pickerLoadGen_) return 0;
        pickerLoading_ = false;
        pickerLoadError_ = p->error;
        pickerLoadAge_ = 0.0f;
        pickerAtDrives_ = p->drives;
        pickerDir_ = p->drives ? std::wstring() : p->dir.wstring();
        pickerEntries_ = std::move(p->entries);
        if (!p->drives) PickerCachePut(pickerDir_, pickerEntries_, p->error);
        pickerSel_ = -1;
        pickerHover_ = -1;
        pickerScroll_ = pickerScrollTarget_ = 0.0f;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_APP_PICKER_WARM: {
        std::unique_ptr<PickerListPayload> p((PickerListPayload*)lp);
        introWarmDone_ = true;
        if (p) {
            if (!p->drives) PickerCachePut(p->dir.wstring(), p->entries, p->error);
            if (pickerOpen_ && !pickerClosing_ && pickerLoading_ &&
                pickerEntries_.empty() &&
                lstrcmpiW(p->dir.c_str(), pickerDir_.c_str()) == 0) {
                // The user opened the folder while its warm scan was finishing.
                pickerLoading_ = false;
                pickerLoadError_ = p->error;
                pickerLoadAge_ = 0.0f;
                pickerEntries_ = std::move(p->entries);
                pickerSel_ = -1;
                pickerHover_ = -1;
                pickerScroll_ = pickerScrollTarget_ = 0.0f;
                ++pickerLoadGen_;
            } else if (!pickerOpen_) {
                pickerWarmDir_ = p->dir;
                pickerWarmEntries_ = std::move(p->entries);
                pickerWarmError_ = p->error;
                pickerWarmReady_ = true;
            }
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_APP_DONE: {
        std::unique_ptr<CrackResult> r((CrackResult*)lp);
        running_ = false;
        if (r && r->ok) {
            stage_ = Stage::Success;
            stageText_ = L"COMPLETE";
            progress_ = 100;
            modalSuccess_ = true;
            modalWarn_ = r->patchesExpected > 0 && r->patchesApplied < r->patchesExpected;
            modalTitle_ = L"Mega Hack installed";
            modalDetail_.clear();
            modalPath_ = r->outputPath;
            modalDelay_ = 0.55f;
        } else {
            stage_ = Stage::Error;
            stageText_ = L"FAILED";
            modalSuccess_ = false;
            modalWarn_ = false;
            modalTitle_ = L"Patch failed";
            modalDetail_ = r ? r->detail : L"Unknown error";
            modalPath_.clear();
            modalDelay_ = 0.35f;
        }
        if (pickerOpen_) ClosePicker();
        version_.Close();
        folder_.Focus(false);
        focusIndex_ = -1;
        keyboardFocus_ = false;
        LayoutModal();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_DROPFILES: {
        HDROP drop = (HDROP)wp;
        const UINT len = DragQueryFileW(drop, 0, nullptr, 0);
        std::wstring dropped;
        if (len > 0) {
            std::vector<wchar_t> buf((size_t)len + 1, 0);
            if (DragQueryFileW(drop, 0, buf.data(), (UINT)buf.size()) > 0)
                dropped.assign(buf.data());
        }
        DragFinish(drop);
        if (!dropped.empty() && !running_) {
            std::error_code ec;
            fs::path p(dropped);
            if (fs::is_regular_file(p, ec) && !ec) {
                ec.clear();
                p = p.parent_path();
            }
            if (!p.empty() && fs::is_directory(p, ec) && !ec) {
                folder_.SetText(p.wstring());
                detected_ = true;
                folderValid_ = true;
                focusIndex_ = 0;
                keyboardFocus_ = false;
                if (pickerOpen_) ClosePicker();
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else {
                ShowError(L"Folder dropped",
                          L"Drop a folder (or a file inside one), not a missing path.",
                          false);
            }
        }
        return 0;
    }

    case WM_CLOSE:
        DestroyWindow(hwnd_);
        return 0;

    case WM_DESTROY:
        DragAcceptFiles(hwnd_, FALSE);
        KillTimer(hwnd_, 1);
        if (memBmp_) { DeleteObject(memBmp_); memBmp_ = nullptr; }
        if (memDC_) { DeleteDC(memDC_); memDC_ = nullptr; }
        if (bgBmp_) { DeleteObject(bgBmp_); bgBmp_ = nullptr; }
        if (bgDC_) { DeleteDC(bgDC_); bgDC_ = nullptr; }
        PostQuitMessage(0);
        return 0;

    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
    if (auto fn = (SetDpiCtxFn)GetProcAddress(GetModuleHandleW(L"user32.dll"),
                                              "SetProcessDpiAwarenessContext"))
        fn((HANDLE)-4);  // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    else
        SetProcessDPIAware();

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    gfx::Init();

    int code = 0;
    {
        App app(inst);
        if (app.Create()) code = app.Run();
    }

    ShutdownWidgetScratch();
    gfx::Shutdown();
    CoUninitialize();
    return code;
}



