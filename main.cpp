#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>

#define WM_TRAY      (WM_USER + 1)
#define ID_TOGGLE_KB 1001
#define ID_EXIT      1002

HHOOK g_hook = nullptr;
bool  g_blocked = false;
NOTIFYICONDATAW g_nid{};

LRESULT CALLBACK KbProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) return 1;           // blocca tutti i tasti
    return CallNextHookEx(nullptr, code, wp, lp);
}

void ToggleKeyboard() {
    g_blocked = !g_blocked;
    if (g_blocked)
        g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, KbProc, GetModuleHandleW(nullptr), 0);
    else {
        UnhookWindowsHookEx(g_hook);
        g_hook = nullptr;
    }
    wcscpy_s(g_nid.szTip, g_blocked ? L"Tastiera: BLOCCATA" : L"Tastiera: attiva");
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

void ShowMenu(HWND hwnd) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (g_blocked ? MF_CHECKED : 0), ID_TOGGLE_KB, L"Blocca tastiera");
    // --- aggiungi qui altri comandi ---
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Esci");

    POINT p; GetCursorPos(&p);
    SetForegroundWindow(hwnd);                 // necessario o il menu non si chiude
    TrackPopupMenu(m, TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd, nullptr);
    DestroyMenu(m);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TRAY:
        if (lp == WM_LBUTTONUP) ToggleKeyboard();   // click sinistro = switch
        if (lp == WM_RBUTTONUP) ShowMenu(hwnd);     // click destro = menu
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == ID_TOGGLE_KB) ToggleKeyboard();
        if (LOWORD(wp) == ID_EXIT) DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_hook) UnhookWindowsHookEx(g_hook);
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.lpszClassName = L"TrayTools";
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowW(L"TrayTools", L"", 0, 0, 0, 0, 0,
                              nullptr, nullptr, hi, nullptr);

    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wcscpy_s(g_nid.szTip, L"Tastiera: attiva");
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}