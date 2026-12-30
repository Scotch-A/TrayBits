// TrayBits v5.0 - flyout in stile Windows 11
//  - unica feature: blocco tastiera (sblocco di emergenza Ctrl+Alt+K)
//  - icona promossa fuori dal menu "^", visibile accanto alla freccetta
//  - rendering atomico: nessun flicker in hover
//  - metriche e tipografia allineate a Windows 11 (Body 14 / Caption 12 / BodyStrong 14)
//  - acrylic dinamico, tema e accento di sistema, architettura a Item estensibile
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
//  METRICHE (valori a 96 DPI, scalati con S())
// ============================================================
namespace M {
    const int PanelW   = 320;   // larghezza flyout
    const int Margin   = 8;     // bordo esterno
    const int Gap      = 2;     // spazio tra item
    const int HeaderH  = 36;    // fascia titolo
    const int Pad      = 12;    // padding interno
    const int Radius   = 4;     // angoli controlli
    const int ToggleH  = 48;    // riga con descrizione
    const int ToggleH1 = 36;    // riga senza descrizione
    const int DropHead = 38;    // testata dropdown
    const int DropRow  = 28;    // voce dropdown
    const int InfoH    = 48;    // casella info
    const int ButtonH  = 32;    // pulsante standard Win11
    const int SwitchW  = 40;
    const int SwitchH  = 20;
    const int BodyPx   = 14;    // Win11 Body
    const int CaptionPx= 12;    // Win11 Caption
    const int TitlePx  = 14;    // Win11 BodyStrong
}

static int g_dpi = 96;
static int S(int v) { return MulDiv(v, g_dpi, 96); }

// ============================================================
//  TEMA DI SISTEMA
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

struct Theme {
    bool  light = false;
    Color text{255,255,255,255}, sub{165,255,255,255};
    Color accent{255,76,194,255};
    Color card{16,255,255,255}, hover{30,255,255,255}, border{26,255,255,255};
    Color offBorder{150,255,255,255}, offKnob{170,255,255,255};
    Color solidBg{255,32,32,32};
    Font* fBody = nullptr; Font* fSmall = nullptr; Font* fTitle = nullptr;
};

// ============================================================
//  HELPER DI DISEGNO (GDI+, antialias)
// ============================================================
static RectF ToRF(const RECT& r) {
    return RectF((REAL)r.left, (REAL)r.top, (REAL)(r.right - r.left), (REAL)(r.bottom - r.top));
}

static void RoundPath(GraphicsPath& p, const RectF& r, float rad) {
    float d = rad * 2.0f;
    if (d > r.Width)  d = r.Width;
    if (d > r.Height) d = r.Height;
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    p.CloseFigure();
}

static void FillRound(Graphics* g, const RECT& r, int radius, Color c) {
    GraphicsPath p; RoundPath(p, ToRF(r), (float)radius);
    SolidBrush b(c); g->FillPath(&b, &p);
}

static void StrokeRound(Graphics* g, const RECT& r, int radius, Color c, float w = 1.0f) {
    GraphicsPath p; RectF rf = ToRF(r); rf.Inflate(-w / 2, -w / 2);
    RoundPath(p, rf, (float)radius);
    Pen pen(c, w); g->DrawPath(&pen, &p);
}

static void Text(Graphics* g, const std::wstring& s, RECT r, Color c, const Font* f,
                 StringAlignment h = StringAlignmentNear) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    SolidBrush b(c);
    StringFormat sf;
    sf.SetAlignment(h);
    sf.SetLineAlignment(StringAlignmentCenter);
    sf.SetTrimming(StringTrimmingEllipsisCharacter);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    g->DrawString(s.c_str(), -1, f, ToRF(r), &sf, &b);
}

// ============================================================
//  ITEM: architettura estensibile del pannello
// ============================================================
struct DrawCtx {
    Graphics* g;
    RECT r;
    bool hot;
    POINT m;
    const Theme& t;
};

class Item {
public:
    virtual ~Item() = default;
    virtual int  Height() const = 0;
    virtual void Draw(const DrawCtx& c) = 0;
    virtual bool Click(POINT /*rel*/) { return false; }
    virtual bool Interactive() const { return true; }
    virtual void Tick() {}
    // true se l'item cambia aspetto anche solo spostando il mouse al suo interno
    virtual bool TracksMouse() const { return false; }
};

// ---------- ON / OFF ----------
class ToggleItem : public Item {
public:
    ToggleItem(std::wstring label, std::wstring desc, std::function<void(bool)> cb)
        : label_(std::move(label)), desc_(std::move(desc)), cb_(std::move(cb)) {}

    int Height() const override { return desc_.empty() ? M::ToggleH1 : M::ToggleH; }

    void Draw(const DrawCtx& c) override {
        Graphics* g = c.g;
        const RECT& r = c.r;
        int pad = S(M::Pad);
        if (c.hot) FillRound(g, r, S(M::Radius), c.t.hover);

        int sw = S(M::SwitchW), sh = S(M::SwitchH);
        int textRight = r.right - pad - sw - S(12);

        if (desc_.empty()) {
            Text(g, label_, {r.left + pad, r.top, textRight, r.bottom}, c.t.text, c.t.fBody);
        } else {
            Text(g, label_, {r.left + pad, r.top + S(6),  textRight, r.top + S(25)}, c.t.text, c.t.fBody);
            Text(g, desc_,  {r.left + pad, r.top + S(25), textRight, r.top + S(42)}, c.t.sub,  c.t.fSmall);
        }

        int sx = r.right - pad - sw, sy = r.top + (r.bottom - r.top - sh) / 2;
        RECT track{sx, sy, sx + sw, sy + sh};
        int k  = sh - S(8);
        int kx = on_ ? sx + sw - S(4) - k : sx + S(4);
        RECT knob{kx, sy + S(4), kx + k, sy + S(4) + k};

        if (on_) {
            FillRound(g, track, sh / 2, c.t.accent);
            FillRound(g, knob, k / 2, Color(255, 255, 255, 255));
        } else {
            StrokeRound(g, track, sh / 2, c.t.offBorder);
            FillRound(g, knob, k / 2, c.t.offKnob);
        }
    }

    bool Click(POINT) override { Set(!on_); return false; }
    void Set(bool v) { on_ = v; if (cb_) cb_(v); }
    bool On() const { return on_; }

private:
    std::wstring label_, desc_;
    bool on_ = false;
    std::function<void(bool)> cb_;
};

// ---------- MENU A TENDINA (disponibile per future feature) ----------
class DropdownItem : public Item {
public:
    DropdownItem(std::wstring label, std::vector<std::wstring> options, int selected,
                 std::function<void(int)> cb)
        : label_(std::move(label)), opts_(std::move(options)), sel_(selected), cb_(std::move(cb)) {
        if (!opts_.empty() && (sel_ < 0 || sel_ >= (int)opts_.size())) sel_ = 0;
    }

    void Sync(std::function<int()> fn) { sync_ = std::move(fn); }
    void Tick() override {
        if (sync_) {
            int i = sync_();
            if (i >= 0 && i < (int)opts_.size()) sel_ = i;
        }
    }

    int  Height() const override { return M::DropHead + (open_ ? (int)opts_.size() * M::DropRow + 4 : 0); }
    bool TracksMouse() const override { return open_; }

    void Draw(const DrawCtx& c) override {
        Graphics* g = c.g;
        const RECT& r = c.r;
        int pad = S(M::Pad), head = S(M::DropHead);
        if (c.hot && c.m.y < head)
            FillRound(g, {r.left, r.top, r.right, r.top + head}, S(M::Radius), c.t.hover);

        Text(g, label_, {r.left + pad, r.top, r.right - S(140), r.top + head}, c.t.text, c.t.fBody);
        Text(g, opts_.empty() ? L"" : opts_[sel_],
             {r.right - S(140), r.top, r.right - pad - S(18), r.top + head},
             c.t.sub, c.t.fBody, StringAlignmentFar);

        Pen pen(c.t.sub, 1.5f);
        pen.SetStartCap(LineCapRound);
        pen.SetEndCap(LineCapRound);
        float cx = (float)(r.right - pad - S(5)), cy = (float)(r.top + head / 2), d = (float)S(4);
        if (!open_) {
            g->DrawLine(&pen, cx - d, cy - d / 2, cx, cy + d / 2);
            g->DrawLine(&pen, cx, cy + d / 2, cx + d, cy - d / 2);
        } else {
            g->DrawLine(&pen, cx - d, cy + d / 2, cx, cy - d / 2);
            g->DrawLine(&pen, cx, cy - d / 2, cx + d, cy + d / 2);
        }

        if (!open_) return;
        int row = S(M::DropRow);
        for (int i = 0; i < (int)opts_.size(); ++i) {
            RECT o{r.left + S(6), r.top + head + i * row, r.right - S(6), r.top + head + (i + 1) * row};
            bool h = c.hot && c.m.y >= o.top - r.top && c.m.y < o.bottom - r.top;
            if (h) FillRound(g, o, S(M::Radius), c.t.hover);
            if (i == sel_)
                FillRound(g, {o.left + S(4), o.top + S(7), o.left + S(7), o.bottom - S(7)}, S(2), c.t.accent);
            Text(g, opts_[i], {o.left + S(14), o.top, o.right - S(8), o.bottom}, c.t.text, c.t.fBody);
        }
    }

    bool Click(POINT rel) override {
        int head = S(M::DropHead);
        if (rel.y < head) { open_ = !open_; return true; }
        int i = (rel.y - head) / S(M::DropRow);
        if (open_ && i >= 0 && i < (int)opts_.size()) {
            sel_ = i;
            if (cb_) cb_(i);
        }
        open_ = false;
        return true;
    }

private:
    std::wstring label_;
    std::vector<std::wstring> opts_;
    int sel_;
    bool open_ = false;
    std::function<void(int)> cb_;
    std::function<int()> sync_;
};

// ---------- CASELLA INFO (disponibile per future feature) ----------
class InfoItem : public Item {
public:
    InfoItem(std::wstring label, std::function<std::wstring()> provider)
        : label_(std::move(label)), fn_(std::move(provider)) { Tick(); }

    int  Height() const override { return M::InfoH; }
    bool Interactive() const override { return false; }
    void Tick() override { if (fn_) value_ = fn_(); }

    void Draw(const DrawCtx& c) override {
        const RECT& r = c.r;
        FillRound(c.g, r, S(M::Radius), c.t.card);
        StrokeRound(c.g, r, S(M::Radius), c.t.border);
        int pad = S(M::Pad);
        Text(c.g, label_, {r.left + pad, r.top + S(6),  r.right - pad, r.top + S(22)}, c.t.sub,  c.t.fSmall);
        Text(c.g, value_, {r.left + pad, r.top + S(22), r.right - pad, r.bottom - S(6)}, c.t.text, c.t.fBody);
    }

private:
    std::wstring label_, value_;
    std::function<std::wstring()> fn_;
};

// ---------- PULSANTE ----------
class ButtonItem : public Item {
public:
    ButtonItem(std::wstring label, std::function<void()> cb)
        : label_(std::move(label)), cb_(std::move(cb)) {}

    int Height() const override { return M::ButtonH; }

    void Draw(const DrawCtx& c) override {
        FillRound(c.g, c.r, S(M::Radius), c.hot ? c.t.hover : c.t.card);
        StrokeRound(c.g, c.r, S(M::Radius), c.t.border);
        Text(c.g, label_, c.r, c.t.text, c.t.fBody, StringAlignmentCenter);
    }

    bool Click(POINT) override { if (cb_) cb_(); return false; }

private:
    std::wstring label_;
    std::function<void()> cb_;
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

    void Create(HINSTANCE hi) {
        HDC sdc = GetDC(nullptr);
        g_dpi = GetDeviceCaps(sdc, LOGPIXELSX);
        ReleaseDC(nullptr, sdc);

        fam_ = new FontFamily(L"Segoe UI Variable Text");
        if (fam_->GetLastStatus() != Ok) { delete fam_; fam_ = new FontFamily(L"Segoe UI"); }

        famTitle_ = new FontFamily(L"Segoe UI Semibold");
        if (famTitle_->GetLastStatus() != Ok) { delete famTitle_; famTitle_ = nullptr; }

        th_.fBody  = new Font(fam_, (REAL)S(M::BodyPx),    FontStyleRegular, UnitPixel);
        th_.fSmall = new Font(fam_, (REAL)S(M::CaptionPx), FontStyleRegular, UnitPixel);
        th_.fTitle = famTitle_
            ? new Font(famTitle_, (REAL)S(M::TitlePx), FontStyleRegular, UnitPixel)
            : new Font(fam_,      (REAL)S(M::TitlePx), FontStyleBold,    UnitPixel);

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

        int corner = 2;                          // DWMWCP_ROUND
        DwmSetWindowAttribute(hwnd_, 33, &corner, sizeof(corner));

        memdc_ = CreateCompatibleDC(nullptr);
        setWCA_ = (SetWCAFn)GetProcAddress(GetModuleHandleW(L"user32.dll"),
                                           "SetWindowCompositionAttribute");
    }

    void Shutdown() {
        delete th_.fBody;  th_.fBody  = nullptr;
        delete th_.fSmall; th_.fSmall = nullptr;
        delete th_.fTitle; th_.fTitle = nullptr;
        delete fam_;       fam_ = nullptr;
        delete famTitle_;  famTitle_ = nullptr;
        if (dib_)   { DeleteObject(dib_); dib_ = nullptr; }
        if (memdc_) { DeleteDC(memdc_);   memdc_ = nullptr; }
    }

    void Toggle() {
        if (IsWindowVisible(hwnd_)) Hide();
        else if (GetTickCount64() - lastHide_ > 250) Show();
    }

private:
    HWND hwnd_ = nullptr;
    std::vector<std::unique_ptr<Item>> items_;
    std::vector<RECT> rects_;
    Theme th_;
    FontFamily* fam_ = nullptr;
    FontFamily* famTitle_ = nullptr;
    SetWCAFn setWCA_ = nullptr;
    bool acrylic_ = false;
    HDC memdc_ = nullptr;
    HBITMAP dib_ = nullptr;
    void* bits_ = nullptr;
    SIZE bb_{};
    SIZE size_{};
    RECT wa_{};
    int hot_ = -1;
    POINT mouse_{};
    bool tracking_ = false;
    ULONGLONG lastHide_ = 0;

    void ApplyTheme() {
        th_.light = LightTheme();
        Color acc = SystemAccent();
        if (th_.light) {
            th_.text = Color(230, 0, 0, 0);          th_.sub = Color(150, 0, 0, 0);
            th_.card = Color(12, 0, 0, 0);           th_.hover = Color(20, 0, 0, 0);
            th_.border = Color(16, 0, 0, 0);
            th_.offBorder = Color(120, 0, 0, 0);     th_.offKnob = Color(140, 0, 0, 0);
            th_.accent = acc;
            th_.solidBg = Color(255, 243, 243, 243);
        } else {
            th_.text = Color(255, 255, 255, 255);    th_.sub = Color(165, 255, 255, 255);
            th_.card = Color(16, 255, 255, 255);     th_.hover = Color(30, 255, 255, 255);
            th_.border = Color(26, 255, 255, 255);
            th_.offBorder = Color(150, 255, 255, 255); th_.offKnob = Color(170, 255, 255, 255);
            th_.accent = Lighten(acc, 0.2f);
            th_.solidBg = Color(255, 32, 32, 32);
        }
    }

    void SetAcrylic() {
        acrylic_ = false;
        DWORD tintAlpha = 0x99;   // 0x00 = solo blur, 0xFF = tinta piena
        DWORD tint = (tintAlpha << 24) | (th_.light ? 0x00F3F3F3u : 0x00202020u);

        if (setWCA_) {
            ACCENT_POLICY p{4 /*ACCENT_ENABLE_ACRYLICBLURBEHIND*/, 0, tint, 0};
            WCA_DATA d{19 /*WCA_ACCENT_POLICY*/, &p, sizeof(p)};
            if (setWCA_(hwnd_, &d)) { acrylic_ = true; return; }
        }
        MARGINS mg{-1, -1, -1, -1};
        DwmExtendFrameIntoClientArea(hwnd_, &mg);
        int type = 3;             // DWMSBT_TRANSIENTWINDOW
        if (SUCCEEDED(DwmSetWindowAttribute(hwnd_, 38, &type, sizeof(type)))) acrylic_ = true;
    }

    void UpdateBorder() {
        COLORREF b = th_.light ? RGB(205, 205, 205) : RGB(70, 70, 70);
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
        rects_.clear();
        int m = S(M::Margin), w = S(M::PanelW), y = S(M::HeaderH), gap = S(M::Gap);
        for (auto& it : items_) {
            int h = S(it->Height());
            rects_.push_back({m, y, w - m, y + h});
            y += h + gap;
        }
        if (!items_.empty()) y -= gap;
        size_ = {w, y + m};
    }

    void Position(UINT flags) {
        int x = wa_.right - size_.cx - S(12);
        int y = wa_.bottom - size_.cy - S(12);
        SetWindowPos(hwnd_, HWND_TOPMOST, x, y, size_.cx, size_.cy, flags);
    }

    void Show() {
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
        Layout();
        Position(SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
        SetTimer(hwnd_, 1, 1000, nullptr);
    }

    void Hide() {
        if (!IsWindowVisible(hwnd_)) return;
        KillTimer(hwnd_, 1);
        ShowWindow(hwnd_, SW_HIDE);
        lastHide_ = GetTickCount64();
    }

    int Hit(POINT p) const {
        for (size_t i = 0; i < rects_.size(); ++i)
            if (PtInRect(&rects_[i], p)) return (int)i;
        return -1;
    }

    void Paint(Graphics* g, RECT rc) {
        if (!acrylic_)
            FillRound(g, {0, 0, rc.right, rc.bottom}, S(8), th_.solidBg);

        std::wstring title = acrylic_ ? L"TrayBits" : L"TrayBits   ·   blur non attivo";
        Text(g, title, {S(14), 0, rc.right - S(14), S(M::HeaderH)}, th_.text, th_.fTitle);

        for (size_t i = 0; i < items_.size(); ++i) {
            const RECT& r = rects_[i];
            bool hot = ((int)i == hot_) && items_[i]->Interactive();
            POINT rel{mouse_.x - r.left, mouse_.y - r.top};
            items_[i]->Draw({g, r, hot, rel, th_});
        }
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
                    Graphics g(&bmp);
                    g.SetSmoothingMode(SmoothingModeAntiAlias);
                    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
                    Paint(&g, rc);
                }
                // unico trasferimento: la superficie finestra non attraversa
                // mai uno stato intermedio trasparente -> nessun flicker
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
            if (changed || (nh >= 0 && items_[nh]->TracksMouse()))
                InvalidateRect(h, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSELEAVE:
            tracking_ = false;
            if (hot_ != -1) {
                hot_ = -1;
                InvalidateRect(h, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONUP: {
            POINT p{(short)LOWORD(l), (short)HIWORD(l)};
            int i = Hit(p);
            if (i >= 0 && items_[i]->Interactive()) {
                POINT rel{p.x - rects_[i].left, p.y - rects_[i].top};
                if (items_[i]->Click(rel)) {
                    Layout();
                    Position(SWP_NOACTIVATE);
                    hot_ = Hit(p);
                }
            }
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }

        case WM_TIMER:
            for (auto& it : items_) it->Tick();
            InvalidateRect(h, nullptr, FALSE);
            return 0;

        case WM_SETTINGCHANGE:
        case WM_DWMCOLORIZATIONCOLORCHANGED:
            ApplyTheme();
            SetAcrylic();
            UpdateBorder();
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
    void Create(HWND hwnd, const wchar_t* tip) {
        nid_.cbSize = sizeof(nid_);
        nid_.hWnd = hwnd;
        nid_.uID = 1;
        nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        nid_.uCallbackMessage = WM_TRAY;
        nid_.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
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
//  PROMOZIONE ICONA: fuori dal menu "^", visibile sulla barra
//
//  Windows non espone un'API per questo: la visibilita' e' una
//  scelta dell'utente (Impostazioni > Personalizzazione > Barra
//  delle applicazioni > Altre icone della barra applicazioni).
//  Su Windows 11 22H2+ tale scelta e' persistita in
//  HKCU\Control Panel\NotifyIconSettings\<id> -> IsPromoted.
//  Qui la allineiamo alla preferenza dell'app, scrivendo solo
//  se necessario. Se la chiave non esiste (Windows 10 o build
//  diverse) non fa nulla: resta valida la via manuale.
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
            return 1;   // blocca tutti gli altri tasti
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
static UINT        g_wmTaskbar = 0;
static Tray        g_tray;
static Flyout      g_flyout;
static ToggleItem* g_kbToggle = nullptr;
static ULONG_PTR   g_gdip = 0;

// >>> QUI AGGIUNGI LE NUOVE FEATURE <<<
static void RegisterFeatures() {
    g_kbToggle = g_flyout.Add<ToggleItem>(L"Blocca tastiera", L"Sblocco di emergenza: Ctrl+Alt+K",
        [](bool on) {
            KeyboardLock::Set(on);
            g_tray.SetTip(on ? L"Tastiera: BLOCCATA" : L"Tastiera: attiva");
        });

    g_flyout.Add<ButtonItem>(L"Esci", [] { PostMessageW(g_main, WM_CLOSE, 0, 0); });
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_wmTaskbar) { g_tray.Readd(); return 0; }
    switch (m) {
    case WM_TRAY:
        if (l == WM_LBUTTONUP || l == WM_RBUTTONUP) g_flyout.Toggle();
        return 0;
    case WM_UNLOCKKB:
        if (g_kbToggle) g_kbToggle->Set(false);
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        KeyboardLock::Set(false);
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
    g_tray.Create(g_main, L"TrayBits");

    // La voce in NotifyIconSettings esiste solo dopo la prima registrazione
    // dell'icona: se abbiamo cambiato la preferenza, ri-registriamo l'icona
    // so che Explorer la rilegga.
    if (TrayPromotion::Apply()) {
        g_tray.Remove();
        g_tray.Create(g_main, L"TrayBits");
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