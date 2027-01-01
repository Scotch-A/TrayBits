// TrayBits v6.1 - flyout nativo in stile Quick Settings (Windows 11)
//  - Blocca tastiera (sblocco di emergenza Ctrl+Alt+K)
//  - Centra finestra: ultima app attiva -> 3/4 dell'area di lavoro, centrata
//  - rendering atomico senza flicker, entrata fade+scale, hover/press animati
//  - acrylic dinamico, tema chiaro/scuro live, architettura a Item estensibile
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <gdiplus.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace Gdiplus;

#define WM_TRAY     (WM_USER + 1)
#define WM_UNLOCKKB (WM_APP + 1)

// ============================================================
//  METRICHE (a 96 DPI, scalate con S()) - riferite ai Quick Settings
// ============================================================
namespace M {
    const int PanelW    = 340;
    const int Pad       = 16;
    const int TileH     = 48;
    const int TileR     = 4;
    const int TileGap   = 8;
    const int TileRowGap= 8;
    const int LabelGap  = 8;
    const int LabelLine = 16;
    const int SepGap    = 10;
    const int BottomH   = 44;
    const int IconPx    = 16;
    const int IconSmPx  = 14;
    const int BodyPx    = 14;
    const int CaptionPx = 12;
}

static int g_dpi = 96;
static int S(int v) { return MulDiv(v, g_dpi, 96); }

// ============================================================
//  SISTEMA: tema, accento, math
// ============================================================
static bool LightTheme() {
    DWORD v = 0, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_DWORD, nullptr, &v, &sz);
    return v != 0;
}

static Color SystemAccent() {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM",
                     L"AccentColor", RRF_RT_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS)
        return Color(255, (BYTE)(v & 0xFF), (BYTE)((v >> 8) & 0xFF), (BYTE)((v >> 16) & 0xFF));
    return Color(255, 0, 120, 212);
}

static Color Lighten(Color c, float k) {
    return Color(c.GetA(),
        (BYTE)(c.GetR() + (255 - c.GetR()) * k),
        (BYTE)(c.GetG() + (255 - c.GetG()) * k),
        (BYTE)(c.GetB() + (255 - c.GetB()) * k));
}

static Color Lerp(Color a, Color b, float t) {
    if (t <= 0.f) return a;
    if (t >= 1.f) return b;
    return Color((BYTE)(a.GetA() + (b.GetA() - a.GetA()) * t),
                 (BYTE)(a.GetR() + (b.GetR() - a.GetR()) * t),
                 (BYTE)(a.GetG() + (b.GetG() - a.GetG()) * t),
                 (BYTE)(a.GetB() + (b.GetB() - a.GetB()) * t));
}

static Color WithAlpha(Color c, float k) {
    int a = (int)(c.GetA() * k);
    if (a < 0) a = 0; if (a > 255) a = 255;
    return Color((BYTE)a, c.GetR(), c.GetG(), c.GetB());
}

static float Approach(float v, float target, float step, bool& busy) {
    if (v < target)      { v += step; if (v >= target) v = target; else busy = true; }
    else if (v > target) { v -= step; if (v <= target) v = target; else busy = true; }
    return v;
}

static float EaseOut(float t) {
    if (t < 0.f) t = 0.f;
    if (t > 1.f) t = 1.f;
    float u = 1.f - t;
    return 1.f - u * u * u;
}

struct Theme {
    bool  light = false;
    Color text{240,255,255,255}, sub{160,255,255,255};
    Color accent{255,76,194,255}, onAccent{255,24,24,24};
    Color tile{18,255,255,255}, hoverOverlay{22,255,255,255}, pressOverlay{46,0,0,0};
    Color border{26,255,255,255}, sep{22,255,255,255};
    Color solidBg{255,32,32,32};
    Font* fBody = nullptr; Font* fSmall = nullptr;
    Font* fIcon = nullptr; Font* fIconSm = nullptr;
    const FontFamily* iconFam = nullptr;
};

// ============================================================
//  FINESTRA BERSAGLIO
//  Quando il flyout e' aperto il foreground e' nostro: l'ultima app
//  "vera" va tracciata prima, con un hook sugli eventi di sistema.
// ============================================================
class TargetWindow {
public:
    static void Start() {
        if (hook_) return;
        hook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                                nullptr, OnForeground, 0, 0,
                                WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    }
    static void Stop() {
        if (hook_) { UnhookWinEvent(hook_); hook_ = nullptr; }
    }
    static void Consider(HWND h) { if (IsRealApp(h)) last_ = h; }
    static HWND Get() { return (last_ && IsWindow(last_)) ? last_ : nullptr; }

    // Ripristina, ridimensiona a 3/4 dell'area di lavoro e centra
    static bool CenterResize() {
        HWND h = Get();
        if (!h) return false;

        if (IsIconic(h) || IsZoomed(h))
            ShowWindow(h, SW_RESTORE);

        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
        RECT wa = mi.rcWork;
        int ww = wa.right - wa.left, wh = wa.bottom - wa.top;

        int tw = MulDiv(ww, 3, 4), th = MulDiv(wh, 3, 4);
        int tx = wa.left + (ww - tw) / 2;
        int ty = wa.top  + (wh - th) / 2;

        // I bordi invisibili di DWM (~7px) fanno parte del rect della finestra
        // ma non si vedono: li compensiamo perche' il 3/4 sia quello visibile.
        RECT wr{}, fr{};
        GetWindowRect(h, &wr);
        if (SUCCEEDED(DwmGetWindowAttribute(h, 9 /*DWMWA_EXTENDED_FRAME_BOUNDS*/,
                                            &fr, sizeof(fr)))) {
            int dl = fr.left - wr.left,  dt = fr.top - wr.top;
            int dr = wr.right - fr.right, db = wr.bottom - fr.bottom;
            if (dl >= 0 && dt >= 0 && dr >= 0 && db >= 0 &&
                dl < 64 && dt < 64 && dr < 64 && db < 64) {
                tx -= dl; ty -= dt;
                tw += dl + dr; th += dt + db;
            }
        }

        SetWindowPos(h, nullptr, tx, ty, tw, th, SWP_NOZORDER | SWP_NOACTIVATE);
        SetForegroundWindow(h);
        return true;
    }

private:
    static bool IsRealApp(HWND h) {
        if (!h || !IsWindow(h) || !IsWindowVisible(h)) return false;

        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == GetCurrentProcessId()) return false;

        wchar_t cls[64] = L"";
        GetClassNameW(h, cls, 64);
        static const wchar_t* skip[] = {
            L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Progman", L"WorkerW",
            L"Windows.UI.Core.CoreWindow", L"XamlExplorerHostIslandWindow",
            L"MultitaskingViewFrame", L"ForegroundStaging", L"NotifyIconOverflowWindow"
        };
        for (const wchar_t* s : skip)
            if (lstrcmpW(cls, s) == 0) return false;

        if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return false;

        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(h, 14 /*DWMWA_CLOAKED*/,
                                            &cloaked, sizeof(cloaked))) && cloaked)
            return false;

        RECT r{};
        GetWindowRect(h, &r);
        if (r.right - r.left < 120 || r.bottom - r.top < 80) return false;

        return true;
    }

    static void CALLBACK OnForeground(HWINEVENTHOOK, DWORD event, HWND h,
                                      LONG idObject, LONG idChild, DWORD, DWORD) {
        if (event != EVENT_SYSTEM_FOREGROUND) return;
        if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
        Consider(h);
    }

    static inline HWND last_ = nullptr;
    static inline HWINEVENTHOOK hook_ = nullptr;
};

// ============================================================
//  HELPER DI DISEGNO
// ============================================================
static RectF ToRF(const RECT& r) {
    return RectF((REAL)r.left, (REAL)r.top, (REAL)(r.right - r.left), (REAL)(r.bottom - r.top));
}

static void RoundPath(GraphicsPath& p, const RectF& r, float rad) {
    float d = rad * 2.0f;
    if (d > r.Width)  d = r.Width;
    if (d > r.Height) d = r.Height;
    if (d < 0.5f) { p.AddRectangle(r); return; }
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    p.CloseFigure();
}

static void FillRound(Gdiplus::Graphics* g, const RECT& r, int radius, Color c) {
    if (c.GetA() == 0) return;
    GraphicsPath p; RoundPath(p, ToRF(r), (float)radius);
    SolidBrush b(c); g->FillPath(&b, &p);
}

static void StrokeRound(Gdiplus::Graphics* g, const RECT& r, int radius, Color c, float w = 1.0f) {
    if (c.GetA() == 0) return;
    GraphicsPath p; RectF rf = ToRF(r); rf.Inflate(-w / 2, -w / 2);
    RoundPath(p, rf, (float)radius);
    Pen pen(c, w); g->DrawPath(&pen, &p);
}

static void Text(Gdiplus::Graphics* g, const std::wstring& s, RECT r, Color c, const Font* f,
                 StringAlignment h = StringAlignmentNear) {
    if (!f || s.empty() || r.right <= r.left || r.bottom <= r.top) return;
    SolidBrush b(c);
    StringFormat sf;
    sf.SetAlignment(h);
    sf.SetLineAlignment(StringAlignmentCenter);
    sf.SetTrimming(StringTrimmingEllipsisCharacter);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    g->DrawString(s.c_str(), -1, f, ToRF(r), &sf, &b);
}

static void TextBlock(Gdiplus::Graphics* g, const std::wstring& s, RECT r, Color c, const Font* f) {
    if (!f || s.empty() || r.right <= r.left || r.bottom <= r.top) return;
    SolidBrush b(c);
    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentNear);
    sf.SetTrimming(StringTrimmingEllipsisWord);
    g->DrawString(s.c_str(), -1, f, ToRF(r), &sf, &b);
}

// Fallback vettoriale se i font icona Fluent/MDL2 non sono disponibili
static void VectorIcon(Gdiplus::Graphics* g, wchar_t glyph, const RECT& b, Color c) {
    Pen pen(c, 1.4f);
    SolidBrush br(c);
    float w = (float)(b.right - b.left), h = (float)(b.bottom - b.top);
    float cx = b.left + w / 2.f, cy = b.top + h / 2.f;

    if (glyph == 0xE765) {                       // tastiera
        RectF r(b.left + 1.f, cy - h * 0.28f, w - 2.f, h * 0.56f);
        GraphicsPath p; RoundPath(p, r, 2.f); g->DrawPath(&pen, &p);
        for (int i = 0; i < 3; ++i)
            g->FillRectangle(&br, r.X + 3.f + i * 4.f, r.Y + 3.f, 2.f, 2.f);
        g->FillRectangle(&br, r.X + 3.f, r.GetBottom() - 5.f, r.Width - 6.f, 2.f);
    } else if (glyph == 0xE740) {                // finestra da ridimensionare
        RectF r(b.left + 1.f, b.top + 2.f, w - 2.f, h - 4.f);
        GraphicsPath p; RoundPath(p, r, 2.f); g->DrawPath(&pen, &p);
        g->DrawLine(&pen, r.X, r.Y + 3.5f, r.GetRight(), r.Y + 3.5f);
    } else if (glyph == 0xE7E8) {                // power
        float d = (w < h ? w : h) - 4.f;
        g->DrawArc(&pen, cx - d / 2.f, cy - d / 2.f, d, d, 300.f, 300.f);
        g->DrawLine(&pen, cx, cy - d / 2.f - 1.f, cx, cy - 1.f);
    } else {                                     // lucchetto
        g->DrawArc(&pen, cx - 4.f, cy - 7.f, 8.f, 9.f, 180.f, 180.f);
        RectF r(cx - 6.f, cy - 2.f, 12.f, 9.f);
        GraphicsPath p; RoundPath(p, r, 2.f); g->FillPath(&br, &p);
    }
}

static void Icon(Gdiplus::Graphics* g, const Font* f, const FontFamily* fam, wchar_t glyph,
                 const RECT& box, Color c) {
    if (f && fam) Text(g, std::wstring(1, glyph), box, c, f, StringAlignmentCenter);
    else          VectorIcon(g, glyph, box, c);
}

// ============================================================
//  ITEM: architettura estensibile (Tile = griglia, Row = riga piena)
// ============================================================
enum class ItemKind { Tile, Row };

struct DrawCtx {
    Gdiplus::Graphics* g;
    RECT r;
    bool hot;
    POINT m;
    const Theme& t;
};

class Item {
public:
    virtual ~Item() = default;
    virtual ItemKind Kind() const { return ItemKind::Row; }
    virtual int  Height() const = 0;
    virtual std::wstring Label() const { return L""; }
    virtual void Draw(const DrawCtx& c) = 0;
    virtual bool Click(POINT /*rel*/) { return false; }
    virtual bool IsEnabled() const { return true; }
    virtual bool Interactive() const { return IsEnabled(); }
    virtual void Tick() {}
    virtual bool Step(float /*dt*/) { return false; }
    virtual void SetPressed(bool) {}
    virtual bool TracksMouse() const { return false; }
};

// ---------- TILE DEI QUICK SETTINGS ----------
class TileItem : public Item {
public:
    TileItem(std::wstring label, wchar_t glyph,
             std::function<bool()> state, std::function<void()> action)
        : label_(std::move(label)), glyph_(glyph),
          state_(std::move(state)), action_(std::move(action)) {}

    TileItem* SetEnabledFn(std::function<bool()> fn) { enabled_ = std::move(fn); return this; }

    ItemKind Kind() const override { return ItemKind::Tile; }
    int Height() const override { return M::TileH; }
    std::wstring Label() const override { return label_; }
    bool IsEnabled() const override { return !enabled_ || enabled_(); }
    void SetPressed(bool p) override { pressed_ = p; }

    bool Step(float dt) override {
        bool busy = false;
        float target = (state_ && state_()) ? 1.0f : 0.0f;
        fill_  = Approach(fill_,  target,           dt / 140.0f, busy);
        hover_ = Approach(hover_, hot_ ? 1.f : 0.f, dt / 90.0f,  busy);
        return busy;
    }

    void Draw(const DrawCtx& c) override {
        hot_ = c.hot;
        float dim = IsEnabled() ? 1.f : 0.4f;
        Gdiplus::Graphics* g = c.g;
        RECT r = c.r;
        if (pressed_) {
            r.left += S(1); r.top += S(1); r.right -= S(1); r.bottom -= S(1);
        }

        FillRound(g, r, S(M::TileR), WithAlpha(Lerp(c.t.tile, c.t.accent, fill_), dim));
        if (hover_ > 0.01f)
            FillRound(g, r, S(M::TileR), WithAlpha(c.t.hoverOverlay, hover_ * dim));
        if (pressed_)
            FillRound(g, r, S(M::TileR), WithAlpha(c.t.pressOverlay, dim));
        if (fill_ < 0.99f)
            StrokeRound(g, r, S(M::TileR), WithAlpha(c.t.border, (1.f - fill_) * dim));

        Icon(g, c.t.fIcon, c.t.iconFam, glyph_, r,
             WithAlpha(Lerp(c.t.text, c.t.onAccent, fill_), dim));
    }

    bool Click(POINT) override { if (action_) action_(); return false; }

private:
    std::wstring label_;
    wchar_t glyph_;
    std::function<bool()> state_;
    std::function<void()> action_;
    std::function<bool()> enabled_;
    float fill_ = 0.f, hover_ = 0.f;
    bool hot_ = false, pressed_ = false;
};

// ============================================================
//  FLYOUT
// ============================================================
struct ACCENT_POLICY { DWORD AccentState; DWORD AccentFlags; DWORD GradientColor; DWORD AnimationId; };
struct WCA_DATA { DWORD Attribute; PVOID pvData; SIZE_T cbData; };
typedef BOOL (WINAPI *SetWCAFn)(HWND, WCA_DATA*);

class Flyout {
public:
    template <class T, class... A>
    T* Add(A&&... a) {
        items_.push_back(std::make_unique<T>(std::forward<A>(a)...));
        return static_cast<T*>(items_.back().get());
    }

    void SetStatusBar(std::function<std::wstring()> text,
                      std::function<wchar_t()> glyph,
                      std::function<bool()> active,
                      std::wstring hint) {
        stText_ = std::move(text);
        stGlyph_ = std::move(glyph);
        stActive_ = std::move(active);
        hint_ = std::move(hint);
    }

    void Create(HINSTANCE hi) {
        HDC sdc = GetDC(nullptr);
        g_dpi = GetDeviceCaps(sdc, LOGPIXELSX);
        ReleaseDC(nullptr, sdc);

        fam_ = new FontFamily(L"Segoe UI Variable Text");
        if (fam_->GetLastStatus() != Ok) { delete fam_; fam_ = new FontFamily(L"Segoe UI"); }

        iconFam_ = new FontFamily(L"Segoe Fluent Icons");
        if (iconFam_->GetLastStatus() != Ok) {
            delete iconFam_;
            iconFam_ = new FontFamily(L"Segoe MDL2 Assets");
            if (iconFam_->GetLastStatus() != Ok) { delete iconFam_; iconFam_ = nullptr; }
        }
        th_.iconFam = iconFam_;

        th_.fBody  = new Font(fam_, (REAL)S(M::BodyPx),    FontStyleRegular, UnitPixel);
        th_.fSmall = new Font(fam_, (REAL)S(M::CaptionPx), FontStyleRegular, UnitPixel);
        if (iconFam_) {
            th_.fIcon   = new Font(iconFam_, (REAL)S(M::IconPx),   FontStyleRegular, UnitPixel);
            th_.fIconSm = new Font(iconFam_, (REAL)S(M::IconSmPx), FontStyleRegular, UnitPixel);
        }

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DROPSHADOW;
        wc.lpfnWndProc = &Flyout::Proc;
        wc.hInstance = hi;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = L"TrayBitsFlyout";
        RegisterClassExW(&wc);

        hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"TrayBits",
                                WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, hi, this);

        int corner = 2;                                   // DWMWCP_ROUND
        DwmSetWindowAttribute(hwnd_, 33, &corner, sizeof(corner));

        memdc_ = CreateCompatibleDC(nullptr);
        setWCA_ = (SetWCAFn)GetProcAddress(GetModuleHandleW(L"user32.dll"),
                                           "SetWindowCompositionAttribute");
    }

    void Shutdown() {
        delete th_.fBody;   th_.fBody   = nullptr;
        delete th_.fSmall;  th_.fSmall  = nullptr;
        delete th_.fIcon;   th_.fIcon   = nullptr;
        delete th_.fIconSm; th_.fIconSm = nullptr;
        delete fam_;        fam_ = nullptr;
        delete iconFam_;    iconFam_ = nullptr;
        th_.iconFam = nullptr;
        if (dib_)   { DeleteObject(dib_); dib_ = nullptr; bits_ = nullptr; }
        if (memdc_) { DeleteDC(memdc_);   memdc_ = nullptr; }
    }

    void Toggle() {
        if (IsWindowVisible(hwnd_)) Hide();
        else if (GetTickCount64() - lastHide_ > 250) Show();
    }

    void Dismiss() { Hide(); }

    void Refresh() {
        for (auto& it : items_) it->Tick();
        StartAnim();
        if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    }

private:
    struct Target { Item* it; RECT body; RECT label; RECT hit; bool tile; };

    HWND hwnd_ = nullptr;
    std::vector<std::unique_ptr<Item>> items_;
    std::vector<Target> targets_;
    Theme th_;
    FontFamily* fam_ = nullptr;
    FontFamily* iconFam_ = nullptr;
    SetWCAFn setWCA_ = nullptr;
    bool acrylic_ = false;
    HDC memdc_ = nullptr;
    HBITMAP dib_ = nullptr;
    void* bits_ = nullptr;
    SIZE bb_{};
    SIZE size_{};
    RECT wa_{};
    int sep1_ = -1, sep2_ = -1, bottomY_ = 0;
    int hot_ = -1, pressed_ = -1;
    POINT mouse_{};
    bool tracking_ = false;
    ULONGLONG lastHide_ = 0;
    float intro_ = 1.f;
    bool animRunning_ = false;
    ULONGLONG lastAnim_ = 0;
    std::function<std::wstring()> stText_;
    std::function<wchar_t()> stGlyph_;
    std::function<bool()> stActive_;
    std::wstring hint_;

    void ApplyTheme() {
        th_.light = LightTheme();
        Color acc = SystemAccent();
        if (th_.light) {
            th_.text = Color(232, 0, 0, 0);        th_.sub = Color(150, 0, 0, 0);
            th_.tile = Color(14, 0, 0, 0);
            th_.hoverOverlay = Color(16, 0, 0, 0); th_.pressOverlay = Color(30, 0, 0, 0);
            th_.border = Color(18, 0, 0, 0);       th_.sep = Color(18, 0, 0, 0);
            th_.accent = acc;                      th_.onAccent = Color(255, 255, 255, 255);
            th_.solidBg = Color(255, 243, 243, 243);
        } else {
            th_.text = Color(240, 255, 255, 255);  th_.sub = Color(160, 255, 255, 255);
            th_.tile = Color(18, 255, 255, 255);
            th_.hoverOverlay = Color(22, 255, 255, 255); th_.pressOverlay = Color(46, 0, 0, 0);
            th_.border = Color(26, 255, 255, 255); th_.sep = Color(22, 255, 255, 255);
            th_.accent = Lighten(acc, 0.25f);      th_.onAccent = Color(255, 24, 24, 24);
            th_.solidBg = Color(255, 32, 32, 32);
        }
    }

    void SetAcrylic() {
        acrylic_ = false;
        DWORD tintAlpha = 0xB3;
        DWORD tint = (tintAlpha << 24) | (th_.light ? 0x00F3F3F3u : 0x00202020u);
        if (setWCA_) {
            ACCENT_POLICY p{4 /*ACCENT_ENABLE_ACRYLICBLURBEHIND*/, 0, tint, 0};
            WCA_DATA d{19 /*WCA_ACCENT_POLICY*/, &p, sizeof(p)};
            if (setWCA_(hwnd_, &d)) { acrylic_ = true; return; }
        }
        MARGINS mg{-1, -1, -1, -1};
        DwmExtendFrameIntoClientArea(hwnd_, &mg);
        int type = 3;                                     // DWMSBT_TRANSIENTWINDOW
        if (SUCCEEDED(DwmSetWindowAttribute(hwnd_, 38, &type, sizeof(type)))) acrylic_ = true;
    }

    void UpdateBorder() {
        COLORREF b = th_.light ? RGB(205, 205, 205) : RGB(72, 72, 72);
        DwmSetWindowAttribute(hwnd_, 34, &b, sizeof(b));
    }

    void EnsureBB(int w, int h) {
        if (dib_ && bb_.cx == w && bb_.cy == h) return;
        if (dib_) { DeleteObject(dib_); dib_ = nullptr; bits_ = nullptr; }
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        dib_ = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits_, nullptr, 0);
        bb_ = {w, h};
    }

    void Layout() {
        targets_.clear();
        std::vector<Item*> tiles, rows;
        for (auto& it : items_) {
            if (it->Kind() == ItemKind::Tile) tiles.push_back(it.get());
            else                              rows.push_back(it.get());
        }

        int w = S(M::PanelW), pad = S(M::Pad), gap = S(M::TileGap);
        int inner = w - pad * 2;
        int cols = tiles.empty() ? 0 : (tiles.size() >= 3 ? 3 : (int)tiles.size());
        int tw = cols ? (inner - gap * (cols - 1)) / cols : 0;
        int th = S(M::TileH);
        int y = pad;

        Bitmap probe(1, 1, PixelFormat32bppPARGB);
        Gdiplus::Graphics mg(&probe);
        StringFormat msf;
        msf.SetFormatFlags(StringFormatFlagsNoWrap);

        for (size_t i = 0; i < tiles.size(); ) {
            int n = cols;
            if ((int)tiles.size() - (int)i < n) n = (int)tiles.size() - (int)i;
            int lines = 1;
            for (int j = 0; j < n; ++j) {
                RectF bb;
                std::wstring lab = tiles[i + j]->Label();
                mg.MeasureString(lab.c_str(), -1, th_.fSmall,
                                 Gdiplus::PointF(0.f, 0.f), &msf, &bb);
                if (bb.Width > (REAL)tw) lines = 2;
            }
            int lh = lines * S(M::LabelLine);
            for (int j = 0; j < n; ++j) {
                int x = pad + j * (tw + gap);
                Target t;
                t.it   = tiles[i + j];
                t.body = {x, y, x + tw, y + th};
                t.label= {t.body.left, t.body.bottom + S(M::LabelGap),
                          t.body.right, t.body.bottom + S(M::LabelGap) + lh};
                t.hit  = {t.body.left, t.body.top, t.body.right, t.label.bottom};
                t.tile = true;
                targets_.push_back(t);
            }
            y += th + S(M::LabelGap) + lh + S(M::TileRowGap);
            i += n;
        }
        if (!tiles.empty()) y -= S(M::TileRowGap);

        y += S(M::SepGap); sep1_ = y; y += 1;

        for (auto* r : rows) {
            int h = S(r->Height());
            Target t;
            t.it = r;
            t.body = {pad, y, w - pad, y + h};
            t.label = {0, 0, 0, 0};
            t.hit = t.body;
            t.tile = false;
            targets_.push_back(t);
            y += h + gap;
        }
        if (!rows.empty()) {
            y -= gap;
            y += S(M::SepGap); sep2_ = y; y += 1;
        } else sep2_ = -1;

        bottomY_ = y;
        y += S(M::BottomH);
        size_ = {w, y};
    }

    void Position(UINT flags) {
        int x = wa_.right - size_.cx - S(12);
        int y = wa_.bottom - size_.cy - S(12);
        SetWindowPos(hwnd_, HWND_TOPMOST, x, y, size_.cx, size_.cy, flags);
    }

    void StartAnim() {
        if (!hwnd_ || animRunning_) return;
        lastAnim_ = GetTickCount64();
        SetTimer(hwnd_, 2, 16, nullptr);
        animRunning_ = true;
    }

    void Show() {
        // prima di prendere il fuoco: qual e' l'app dell'utente?
        TargetWindow::Consider(GetForegroundWindow());

        POINT cp;
        GetCursorPos(&cp);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromPoint(cp, MONITOR_DEFAULTTONEAREST), &mi);
        wa_ = mi.rcWork;

        ApplyTheme();
        SetAcrylic();
        UpdateBorder();

        for (auto& it : items_) it->Tick();
        hot_ = -1;
        pressed_ = -1;
        intro_ = 0.f;
        Layout();
        Position(SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
        SetTimer(hwnd_, 1, 1000, nullptr);
        StartAnim();
    }

    void Hide() {
        if (!IsWindowVisible(hwnd_)) return;
        KillTimer(hwnd_, 1);
        KillTimer(hwnd_, 2);
        animRunning_ = false;
        ShowWindow(hwnd_, SW_HIDE);
        lastHide_ = GetTickCount64();
    }

    int Hit(POINT p) const {
        for (size_t i = 0; i < targets_.size(); ++i)
            if (PtInRect(&targets_[i].hit, p)) return (int)i;
        return -1;
    }

    void Sep(Gdiplus::Graphics* g, int w, int y) {
        SolidBrush b(th_.sep);
        g->FillRectangle(&b, 0.f, (REAL)y, (REAL)w, 1.f);
    }

    void BottomBar(Gdiplus::Graphics* g, int w) {
        int pad = S(M::Pad);
        RECT bar{0, bottomY_, w, bottomY_ + S(M::BottomH)};
        bool active = stActive_ && stActive_();
        Color c = active ? th_.accent : th_.sub;

        RECT ic{pad, bar.top, pad + S(16), bar.bottom};
        Icon(g, th_.fIconSm, th_.iconFam, stGlyph_ ? stGlyph_() : (wchar_t)0xE765, ic, c);

        std::wstring s = stText_ ? stText_() : L"";
        if (!acrylic_) s += L"  ·  blur off";

        int hintW = S(88);
        RECT tx{pad + S(24), bar.top, w - pad - hintW, bar.bottom};
        Text(g, s, tx, th_.text, th_.fSmall);

        RECT hr{w - pad - hintW, bar.top, w - pad, bar.bottom};
        Text(g, hint_, hr, th_.sub, th_.fSmall, StringAlignmentFar);
    }

    void Paint(Gdiplus::Graphics* g, RECT rc) {
        if (!acrylic_)
            FillRound(g, {0, 0, rc.right, rc.bottom}, S(8), th_.solidBg);

        float e = EaseOut(intro_);
        float sc = 0.96f + 0.04f * e;
        float cx = rc.right / 2.f, cy = rc.bottom / 2.f;
        g->TranslateTransform(cx, cy);
        g->ScaleTransform(sc, sc);
        g->TranslateTransform(-cx, -cy);

        for (size_t i = 0; i < targets_.size(); ++i) {
            const Target& t = targets_[i];
            bool hot = ((int)i == hot_) && t.it->Interactive();
            POINT rel{mouse_.x - t.body.left, mouse_.y - t.body.top};
            t.it->Draw({g, t.body, hot, rel, th_});
            if (t.tile) {
                Color lc = t.it->IsEnabled() ? th_.text : WithAlpha(th_.text, 0.4f);
                TextBlock(g, t.it->Label(), t.label, lc, th_.fSmall);
            }
        }

        if (sep1_ >= 0) Sep(g, rc.right, sep1_);
        if (sep2_ >= 0) Sep(g, rc.right, sep2_);
        BottomBar(g, rc.right);
    }

    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        Flyout* self;
        if (m == WM_NCCREATE) {
            self = (Flyout*)((CREATESTRUCTW*)l)->lpCreateParams;
            SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
        } else {
            self = (Flyout*)GetWindowLongPtrW(h, GWLP_USERDATA);
        }
        if (!self) return DefWindowProcW(h, m, w, l);
        return self->Handle(h, m, w, l);
    }

    LRESULT Handle(HWND h, UINT m, WPARAM w, LPARAM l) {
        switch (m) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            int w = rc.right, hh = rc.bottom;
            EnsureBB(w, hh);
            if (dib_ && bits_ && memdc_) {
                memset(bits_, 0, (size_t)w * hh * 4);
                {
                    Bitmap bmp(w, hh, w * 4, PixelFormat32bppPARGB, (BYTE*)bits_);
                    Gdiplus::Graphics g(&bmp);
                    g.SetSmoothingMode(SmoothingModeAntiAlias);
                    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
                    Paint(&g, rc);
                }
                float e = EaseOut(intro_);
                if (e < 0.999f) {
                    unsigned k = (unsigned)(e * 255.f);
                    BYTE* p = (BYTE*)bits_;
                    size_t n = (size_t)w * hh * 4;
                    for (size_t i = 0; i < n; ++i) p[i] = (BYTE)((p[i] * k) / 255u);
                }
                HGDIOBJ old = SelectObject(memdc_, dib_);
                BitBlt(dc, 0, 0, w, hh, memdc_, 0, 0, SRCCOPY);
                SelectObject(memdc_, old);
            }
            EndPaint(h, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!tracking_) {
                TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, h, 0};
                TrackMouseEvent(&t);
                tracking_ = true;
            }
            mouse_ = {(short)LOWORD(l), (short)HIWORD(l)};
            int nh = Hit(mouse_);
            bool changed = (nh != hot_);
            hot_ = nh;
            if (changed || (nh >= 0 && targets_[nh].it->TracksMouse())) {
                StartAnim();
                InvalidateRect(h, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            tracking_ = false;
            if (pressed_ >= 0) { targets_[pressed_].it->SetPressed(false); pressed_ = -1; }
            if (hot_ != -1) hot_ = -1;
            StartAnim();
            InvalidateRect(h, nullptr, FALSE);
            return 0;

        case WM_LBUTTONDOWN: {
            POINT p{(short)LOWORD(l), (short)HIWORD(l)};
            int i = Hit(p);
            if (i >= 0 && targets_[i].it->Interactive()) {
                pressed_ = i;
                targets_[i].it->SetPressed(true);
                InvalidateRect(h, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            POINT p{(short)LOWORD(l), (short)HIWORD(l)};
            int i = Hit(p);
            int was = pressed_;
            if (was >= 0) { targets_[was].it->SetPressed(false); pressed_ = -1; }
            if (i >= 0 && i == was && targets_[i].it->Interactive()) {
                POINT rel{p.x - targets_[i].body.left, p.y - targets_[i].body.top};
                if (targets_[i].it->Click(rel)) {
                    Layout();
                    Position(SWP_NOACTIVATE);
                    hot_ = Hit(p);
                }
            }
            StartAnim();
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }

        case WM_TIMER:
            if (w == 1) {
                for (auto& it : items_) it->Tick();
                StartAnim();
                InvalidateRect(h, nullptr, FALSE);
            } else if (w == 2) {
                ULONGLONG now = GetTickCount64();
                float dt = (float)(now - lastAnim_);
                lastAnim_ = now;
                if (dt > 50.f) dt = 50.f;
                bool busy = false;
                if (intro_ < 1.f) {
                    intro_ += dt / 160.f;
                    if (intro_ >= 1.f) intro_ = 1.f; else busy = true;
                }
                for (auto& it : items_) { bool b = it->Step(dt); busy = busy || b; }
                InvalidateRect(h, nullptr, FALSE);
                if (!busy) { KillTimer(h, 2); animRunning_ = false; }
            }
            return 0;

        case WM_SETTINGCHANGE:
        case WM_DWMCOLORIZATIONCOLORCHANGED:
            ApplyTheme();
            SetAcrylic();
            UpdateBorder();
            Layout();
            if (IsWindowVisible(hwnd_)) Position(SWP_NOACTIVATE);
            InvalidateRect(h, nullptr, FALSE);
            return 0;

        case WM_ACTIVATE:
            if (LOWORD(w) == WA_INACTIVE) Hide();
            return 0;

        case WM_KEYDOWN:
            if (w == VK_ESCAPE) Hide();
            return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }
};

// ============================================================
//  TRAY
// ============================================================
class Tray {
public:
    void Create(HWND hwnd, HINSTANCE hi, const wchar_t* tip) {
        wchar_t path[MAX_PATH * 2];
        GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
        HICON h = ExtractIconW(hi, path, 0);
        if (!h || h == (HICON)(UINT_PTR)1) h = LoadIconW(nullptr, IDI_APPLICATION);

        nid_.cbSize = sizeof(nid_);
        nid_.hWnd = hwnd;
        nid_.uID = 1;
        nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        nid_.uCallbackMessage = WM_TRAY;
        nid_.hIcon = h;
        wcscpy_s(nid_.szTip, tip);
        Shell_NotifyIconW(NIM_ADD, &nid_);
    }
    void SetTip(const wchar_t* tip) {
        wcscpy_s(nid_.szTip, tip);
        Shell_NotifyIconW(NIM_MODIFY, &nid_);
    }
    void Readd()  { Shell_NotifyIconW(NIM_ADD, &nid_); }
    void Remove() { Shell_NotifyIconW(NIM_DELETE, &nid_); }

private:
    NOTIFYICONDATAW nid_{};
};

// ============================================================
//  PROMOZIONE ICONA (fuori dal menu "^")
// ============================================================
class TrayPromotion {
public:
    static bool Apply() {
        const DWORD CAP = MAX_PATH * 2;
        wchar_t exe[MAX_PATH * 2];
        DWORD n = GetModuleFileNameW(nullptr, exe, CAP);
        if (n == 0 || n >= CAP) return false;

        HKEY root = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\NotifyIconSettings",
                          0, KEY_READ | KEY_WRITE, &root) != ERROR_SUCCESS)
            return false;

        bool changed = false;
        for (DWORD i = 0; ; ++i) {
            wchar_t name[256];
            DWORD len = 256;
            if (RegEnumKeyExW(root, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
                break;

            HKEY k = nullptr;
            if (RegOpenKeyExW(root, name, 0, KEY_READ | KEY_WRITE, &k) != ERROR_SUCCESS)
                continue;

            wchar_t path[MAX_PATH * 2];
            DWORD sz = sizeof(path), type = 0;
            if (RegQueryValueExW(k, L"ExecutablePath", nullptr, &type,
                                 (BYTE*)path, &sz) == ERROR_SUCCESS && type == REG_SZ) {
                DWORD chars = sz / sizeof(wchar_t);
                path[(chars < CAP) ? chars : CAP - 1] = L'\0';
                if (lstrcmpiW(path, exe) == 0) {
                    DWORD v = 0, vsz = sizeof(v), vt = 0;
                    bool already = (RegQueryValueExW(k, L"IsPromoted", nullptr, &vt,
                                                     (BYTE*)&v, &vsz) == ERROR_SUCCESS
                                    && vt == REG_DWORD && v == 1);
                    if (!already) {
                        v = 1;
                        if (RegSetValueExW(k, L"IsPromoted", 0, REG_DWORD,
                                           (const BYTE*)&v, sizeof(v)) == ERROR_SUCCESS)
                            changed = true;
                    }
                }
            }
            RegCloseKey(k);
        }
        RegCloseKey(root);
        return changed;
    }
};

static HWND g_main = nullptr;

// ============================================================
//  FEATURE
// ============================================================
class KeyboardLock {
public:
    static void Set(bool on) {
        if (on && !hook_) {
            ctrl_ = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            alt_  = (GetAsyncKeyState(VK_MENU)    & 0x8000) != 0;
            hook_ = SetWindowsHookExW(WH_KEYBOARD_LL, Proc, GetModuleHandleW(nullptr), 0);
        } else if (!on && hook_) {
            UnhookWindowsHookEx(hook_);
            hook_ = nullptr;
        }
    }
    static bool On() { return hook_ != nullptr; }

private:
    static LRESULT CALLBACK Proc(int code, WPARAM wp, LPARAM lp) {
        if (code == HC_ACTION) {
            const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)lp;
            bool down = !(k->flags & LLKHF_UP);

            if (k->vkCode == VK_LCONTROL || k->vkCode == VK_RCONTROL || k->vkCode == VK_CONTROL) ctrl_ = down;
            if (k->vkCode == VK_LMENU    || k->vkCode == VK_RMENU    || k->vkCode == VK_MENU)    alt_  = down;

            // sblocco di emergenza: funziona sempre, anche a pannello chiuso
            if (down && k->vkCode == 'K' && ctrl_ && alt_) {
                PostMessageW(g_main, WM_UNLOCKKB, 0, 0);
                return 1;
            }
            return 1;
        }
        return CallNextHookEx(nullptr, code, wp, lp);
    }
    static inline HHOOK hook_ = nullptr;
    static inline bool ctrl_ = false;
    static inline bool alt_ = false;
};

// ============================================================
//  APP
// ============================================================
static UINT      g_wmTaskbar = 0;
static Tray      g_tray;
static Flyout    g_flyout;
static ULONG_PTR g_gdip = 0;

static void SyncTip() {
    g_tray.SetTip(KeyboardLock::On() ? L"TrayBits · tastiera bloccata" : L"TrayBits");
}

// >>> QUI AGGIUNGI LE NUOVE FEATURE <<<
static void RegisterFeatures() {
    g_flyout.Add<TileItem>(L"Blocca tastiera", (wchar_t)0xE765,
        [] { return KeyboardLock::On(); },
        [] { KeyboardLock::Set(!KeyboardLock::On()); SyncTip(); });

    g_flyout.Add<TileItem>(L"Centra finestra", (wchar_t)0xE740, nullptr,
        [] {
            g_flyout.Dismiss();
            TargetWindow::CenterResize();
        })
        ->SetEnabledFn([] { return TargetWindow::Get() != nullptr; });

    g_flyout.Add<TileItem>(L"Esci", (wchar_t)0xE7E8, nullptr,
        [] { PostMessageW(g_main, WM_CLOSE, 0, 0); });

    g_flyout.SetStatusBar(
        [] { return KeyboardLock::On() ? L"Tastiera bloccata" : L"Tastiera attiva"; },
        [] { return KeyboardLock::On() ? (wchar_t)0xE72E : (wchar_t)0xE765; },
        [] { return KeyboardLock::On(); },
        L"Ctrl+Alt+K");
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_wmTaskbar) { g_tray.Readd(); return 0; }
    switch (m) {
    case WM_TRAY:
        if (l == WM_LBUTTONUP || l == WM_RBUTTONUP) g_flyout.Toggle();
        return 0;
    case WM_UNLOCKKB:
        KeyboardLock::Set(false);
        SyncTip();
        g_flyout.Refresh();
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        KeyboardLock::Set(false);
        TargetWindow::Stop();
        g_tray.Remove();
        g_flyout.Shutdown();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"TrayBits_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(mutex); return 0; }

    SetProcessDPIAware();
    GdiplusStartupInput gdiInput;
    GdiplusStartup(&g_gdip, &gdiInput, nullptr);
    g_wmTaskbar = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSW wc{};
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hi;
    wc.lpszClassName = L"TrayBitsMain";
    RegisterClassW(&wc);
    g_main = CreateWindowW(L"TrayBitsMain", L"", 0, 0, 0, 0, 0, nullptr, nullptr, hi, nullptr);

    g_flyout.Create(hi);
    RegisterFeatures();
    g_tray.Create(g_main, hi, L"TrayBits");
    TargetWindow::Start();

    if (TrayPromotion::Apply()) {
        g_tray.Remove();
        g_tray.Create(g_main, hi, L"TrayBits");
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    GdiplusShutdown(g_gdip);
    CloseHandle(mutex);
    return 0;
}