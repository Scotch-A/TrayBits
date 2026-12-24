// TrayTools v2 - architettura a "Item" estensibile
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#define WM_TRAY (WM_USER + 1)

// ============================================================
//  UTILITY: DPI, tema, helper di disegno
// ============================================================
static int g_dpi = 96;
static int S(int v) { return MulDiv(v, g_dpi, 96); }

struct Theme {
    COLORREF bg     = RGB(32, 32, 32);
    COLORREF card   = RGB(44, 44, 44);
    COLORREF hover  = RGB(55, 55, 55);
    COLORREF text   = RGB(255, 255, 255);
    COLORREF sub    = RGB(160, 160, 160);
    COLORREF accent = RGB(0, 120, 212);
    COLORREF off    = RGB(85, 85, 85);
    COLORREF line   = RGB(60, 60, 60);
    HFONT fNormal = nullptr, fSmall = nullptr, fTitle = nullptr;
};

static void FillRound(HDC dc, RECT r, int radius, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    HPEN   p = CreatePen(PS_SOLID, 1, c);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius * 2, radius * 2);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}

static void Text(HDC dc, const std::wstring& s, RECT r, COLORREF c, HFONT f,
                 UINT flags = DT_LEFT | DT_VCENTER) {
    SetTextColor(dc, c);
    HGDIOBJ old = SelectObject(dc, f);
    DrawTextW(dc, s.c_str(), -1, &r, flags | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
}

// ============================================================
//  ITEM: classe base di ogni elemento del pannello
// ============================================================
struct DrawCtx {
    HDC dc;
    RECT r;          // rettangolo dell'item (coordinate finestra)
    bool hot;        // mouse sopra l'item
    POINT m;         // mouse relativo all'angolo in alto a sinistra dell'item
    const Theme& t;
};

class Item {
public:
    virtual ~Item() = default;
    virtual int  Height() const = 0;                    // altezza a 96 DPI
    virtual void Draw(const DrawCtx& c) = 0;
    virtual bool Click(POINT /*rel*/) { return false; } // true = l'altezza e' cambiata
    virtual bool Interactive() const { return true; }
    virtual void Tick() {}                              // chiamato ogni secondo a pannello aperto
};

// ---------- ON / OFF ----------
class ToggleItem : public Item {
public:
    ToggleItem(std::wstring label, std::wstring desc, std::function<void(bool)> cb)
        : label_(std::move(label)), desc_(std::move(desc)), cb_(std::move(cb)) {}

    int Height() const override { return 52; }

    void Draw(const DrawCtx& c) override {
        const RECT& r = c.r;
        int pad = S(12);
        if (c.hot) FillRound(c.dc, r, S(6), c.t.hover);

        int textRight = r.right - S(70);
        if (desc_.empty()) {
            Text(c.dc, label_, {r.left + pad, r.top, textRight, r.bottom}, c.t.text, c.t.fNormal);
        } else {
            Text(c.dc, label_, {r.left + pad, r.top + S(8), textRight, r.top + S(28)}, c.t.text, c.t.fNormal);
            Text(c.dc, desc_, {r.left + pad, r.top + S(28), textRight, r.bottom - S(6)}, c.t.sub, c.t.fSmall);
        }

        int sw = S(40), sh = S(20);
        int sx = r.right - pad - sw, sy = r.top + (r.bottom - r.top - sh) / 2;
        FillRound(c.dc, {sx, sy, sx + sw, sy + sh}, sh / 2, on_ ? c.t.accent : c.t.off);
        int k = sh - S(8);
        int kx = on_ ? sx + sw - S(4) - k : sx + S(4);
        FillRound(c.dc, {kx, sy + S(4), kx + k, sy + S(4) + k}, k / 2, RGB(255, 255, 255));
    }

    bool Click(POINT) override { Set(!on_); return false; }
    void Set(bool v) { on_ = v; if (cb_) cb_(v); }
    bool On() const { return on_; }

private:
    std::wstring label_, desc_;
    bool on_ = false;
    std::function<void(bool)> cb_;
};

// ---------- MENU A TENDINA ----------
class DropdownItem : public Item {
public:
    DropdownItem(std::wstring label, std::vector<std::wstring> options, int selected,
                 std::function<void(int)> cb)
        : label_(std::move(label)), opts_(std::move(options)), sel_(selected), cb_(std::move(cb)) {}

    int Height() const override { return 52 + (open_ ? (int)opts_.size() * 32 + 4 : 0); }

    void Draw(const DrawCtx& c) override {
        const RECT& r = c.r;
        int pad = S(12), head = S(52);
        bool hotHead = c.hot && c.m.y < head;
        if (hotHead) FillRound(c.dc, {r.left, r.top, r.right, r.top + head}, S(6), c.t.hover);

        Text(c.dc, label_, {r.left + pad, r.top, r.right - S(150), r.top + head}, c.t.text, c.t.fNormal);
        Text(c.dc, opts_.empty() ? L"" : opts_[sel_], {r.right - S(150), r.top, r.right - pad - S(20), r.top + head},
             c.t.sub, c.t.fNormal, DT_RIGHT | DT_VCENTER);

        // freccetta
        HPEN p = CreatePen(PS_SOLID, S(2) > 1 ? S(2) : 1, c.t.sub);
        HGDIOBJ op = SelectObject(c.dc, p);
        int cx = r.right - pad - S(6), cy = r.top + head / 2, d = S(4);
        if (!open_) {
            MoveToEx(c.dc, cx - d, cy - d / 2, nullptr);
            LineTo(c.dc, cx, cy + d / 2);
            LineTo(c.dc, cx + d + 1, cy - d / 2 - 1);
        } else {
            MoveToEx(c.dc, cx - d, cy + d / 2, nullptr);
            LineTo(c.dc, cx, cy - d / 2);
            LineTo(c.dc, cx + d + 1, cy + d / 2 + 1);
        }
        SelectObject(c.dc, op);
        DeleteObject(p);

        if (!open_) return;
        for (int i = 0; i < (int)opts_.size(); ++i) {
            RECT o{r.left + S(8), r.top + head + i * S(32), r.right - S(8), r.top + head + (i + 1) * S(32)};
            bool h = c.hot && c.m.y >= o.top - r.top && c.m.y < o.bottom - r.top;
            if (h) FillRound(c.dc, o, S(6), c.t.hover);
            if (i == sel_)
                FillRound(c.dc, {o.left + S(4), o.top + S(9), o.left + S(7), o.bottom - S(9)}, S(1), c.t.accent);
            Text(c.dc, opts_[i], {o.left + S(16), o.top, o.right - S(8), o.bottom}, c.t.text, c.t.fNormal);
        }
    }

    bool Click(POINT rel) override {
        int head = S(52);
        if (rel.y < head) { open_ = !open_; return true; }
        int i = (rel.y - head) / S(32);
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
};

// ---------- CASELLA INFO (si aggiorna ogni secondo) ----------
class InfoItem : public Item {
public:
    InfoItem(std::wstring label, std::function<std::wstring()> provider)
        : label_(std::move(label)), fn_(std::move(provider)) { Tick(); }

    int  Height() const override { return 56; }
    bool Interactive() const override { return false; }
    void Tick() override { if (fn_) value_ = fn_(); }

    void Draw(const DrawCtx& c) override {
        const RECT& r = c.r;
        FillRound(c.dc, r, S(6), c.t.card);
        int pad = S(12);
        Text(c.dc, label_, {r.left + pad, r.top + S(8), r.right - pad, r.top + S(26)}, c.t.sub, c.t.fSmall);
        Text(c.dc, value_, {r.left + pad, r.top + S(26), r.right - pad, r.bottom - S(6)}, c.t.text, c.t.fNormal);
    }

private:
    std::wstring label_, value_;
    std::function<std::wstring()> fn_;
};

// ---------- PULSANTE (esegue un'azione) ----------
class ButtonItem : public Item {
public:
    ButtonItem(std::wstring label, std::function<void()> cb)
        : label_(std::move(label)), cb_(std::move(cb)) {}

    int Height() const override { return 40; }

    void Draw(const DrawCtx& c) override {
        FillRound(c.dc, c.r, S(6), c.hot ? c.t.hover : c.t.card);
        Text(c.dc, label_, c.r, c.t.text, c.t.fNormal, DT_CENTER | DT_VCENTER);
    }

    bool Click(POINT) override { if (cb_) cb_(); return false; }

private:
    std::wstring label_;
    std::function<void()> cb_;
};

// ============================================================
//  FLYOUT: la finestra del pannello
// ============================================================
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

        th_.fNormal = MakeFont(15, FW_NORMAL);
        th_.fSmall  = MakeFont(12, FW_NORMAL);
        th_.fTitle  = MakeFont(16, FW_SEMIBOLD);

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DROPSHADOW;
        wc.lpfnWndProc = &Flyout::Proc;
        wc.hInstance = hi;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"TrayToolsFlyout";
        RegisterClassExW(&wc);

        hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"TrayTools",
                                WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, hi, this);

        // Angoli arrotondati e bordo (Windows 11; su Windows 10 vengono ignorati)
        int corner = 2;                       // DWMWCP_ROUND
        COLORREF border = th_.line;
        DwmSetWindowAttribute(hwnd_, 33, &corner, sizeof(corner));   // DWMWA_WINDOW_CORNER_PREFERENCE
        DwmSetWindowAttribute(hwnd_, 34, &border, sizeof(border));   // DWMWA_BORDER_COLOR
    }

    void Toggle() {
        if (IsWindowVisible(hwnd_)) Hide();
        else if (GetTickCount64() - lastHide_ > 250) Show();   // evita riapertura immediata dopo il click sull'icona
    }

private:
    HWND hwnd_ = nullptr;
    std::vector<std::unique_ptr<Item>> items_;
    std::vector<RECT> rects_;
    Theme th_;
    SIZE size_{};
    RECT wa_{};
    int hot_ = -1;
    POINT mouse_{};
    bool tracking_ = false;
    ULONGLONG lastHide_ = 0;

    HFONT MakeFont(int px, int weight) {
        return CreateFontW(-S(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    }

    void Layout() {
        rects_.clear();
        int m = S(8), w = S(320), y = S(44);
        for (auto& it : items_) {
            int h = S(it->Height());
            rects_.push_back({m, y, w - m, y + h});
            y += h + S(4);
        }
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

    void Paint(HDC dc, RECT rc) {
        HBRUSH bg = CreateSolidBrush(th_.bg);
        FillRect(dc, &rc, bg);
        DeleteObject(bg);
        SetBkMode(dc, TRANSPARENT);

        Text(dc, L"Tray Tools", {S(16), 0, rc.right - S(16), S(44)}, th_.text, th_.fTitle);

        for (size_t i = 0; i < items_.size(); ++i) {
            const RECT& r = rects_[i];
            bool hot = ((int)i == hot_) && items_[i]->Interactive();
            POINT rel{mouse_.x - r.left, mouse_.y - r.top};
            items_[i]->Draw({dc, r, hot, rel, th_});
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
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
            HGDIOBJ old = SelectObject(mem, bmp);
            Paint(mem, rc);
            BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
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
            hot_ = Hit(mouse_);
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSELEAVE:
            tracking_ = false;
            hot_ = -1;
            InvalidateRect(h, nullptr, FALSE);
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
//  TRAY: icona nell'area di notifica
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
    void Readd()  { Shell_NotifyIconW(NIM_ADD, &nid_); }   // dopo un riavvio di Explorer
    void Remove() { Shell_NotifyIconW(NIM_DELETE, &nid_); }

private:
    NOTIFYICONDATAW nid_{};
};

// ============================================================
//  FEATURE: logica delle funzioni (una classe per feature)
// ============================================================
class KeyboardLock {
public:
    static void Set(bool on) {
        if (on && !hook_)
            hook_ = SetWindowsHookExW(WH_KEYBOARD_LL, Proc, GetModuleHandleW(nullptr), 0);
        else if (!on && hook_) {
            UnhookWindowsHookEx(hook_);
            hook_ = nullptr;
        }
    }
    static bool On() { return hook_ != nullptr; }

private:
    static LRESULT CALLBACK Proc(int code, WPARAM wp, LPARAM lp) {
        if (code == HC_ACTION) return 1;   // blocca tutti i tasti
        return CallNextHookEx(nullptr, code, wp, lp);
    }
    static inline HHOOK hook_ = nullptr;
};

// ============================================================
//  APP
// ============================================================
static HWND   g_main = nullptr;
static UINT   g_wmTaskbar = 0;
static Tray   g_tray;
static Flyout g_flyout;

// >>> QUI AGGIUNGI LE NUOVE FEATURE <<<
static void RegisterFeatures() {
    g_flyout.Add<ToggleItem>(L"Blocca tastiera", L"Disattiva tutti i tasti finché non lo riattivi",
        [](bool on) {
            KeyboardLock::Set(on);
            g_tray.SetTip(on ? L"Tastiera: BLOCCATA" : L"Tastiera: attiva");
        });

    // Esempi (decommenta per provare):
    // g_flyout.Add<DropdownItem>(L"Profilo", std::vector<std::wstring>{L"Normale", L"Gaming", L"Lavoro"}, 0,
    //     [](int i) { /* azione */ });
    // g_flyout.Add<InfoItem>(L"Ora", [] {
    //     SYSTEMTIME t; GetLocalTime(&t);
    //     wchar_t b[32]; swprintf(b, 32, L"%02d:%02d:%02d", t.wHour, t.wMinute, t.wSecond);
    //     return std::wstring(b);
    // });

    g_flyout.Add<ButtonItem>(L"Esci", [] { PostMessageW(g_main, WM_CLOSE, 0, 0); });
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_wmTaskbar) { g_tray.Readd(); return 0; }
    switch (m) {
    case WM_TRAY:
        if (l == WM_LBUTTONUP || l == WM_RBUTTONUP) g_flyout.Toggle();
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        KeyboardLock::Set(false);
        g_tray.Remove();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    SetProcessDPIAware();
    g_wmTaskbar = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSW wc{};
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hi;
    wc.lpszClassName = L"TrayToolsMain";
    RegisterClassW(&wc);
    g_main = CreateWindowW(L"TrayToolsMain", L"", 0, 0, 0, 0, 0, nullptr, nullptr, hi, nullptr);

    g_flyout.Create(hi);
    RegisterFeatures();
    g_tray.Create(g_main, L"Tray Tools");

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}