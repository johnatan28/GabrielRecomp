#include <windows.h>
#include <shellapi.h>
#include <wchar.h>
#include "vh_options_window.h"
#include "vh_settings.h"

enum {
    IDC_SCALE = 101, IDC_ASPECT, IDC_VSYNC, IDC_FULL, IDC_DEFAULTS, IDC_FOLDER, IDC_STATUS
};

typedef struct {
    const wchar_t *ini, *data;
    int built, result, dpi;
    HFONT font;
    HWND scale, aspect, vsync, full, status;
} Ui;

static int px(const Ui *u, int dip) { return MulDiv(dip, u->dpi, 96); }

static HWND add(Ui *u, HWND parent, const wchar_t *cls, const wchar_t *text, DWORD style,
                int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, px(u, x), px(u, y), px(u, w),
                             px(u, h), parent, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)u->font, TRUE);
    return c;
}

static void show_settings(Ui *u, const VhSettings *s)
{
    int i;
    for (i = 0; i < vh_settings_scale_count(); i++)
        if (vh_settings_scale_value(i) == s->scale)
            SendMessageW(u->scale, CB_SETCURSEL, i, 0);
    SendMessageW(u->aspect, CB_SETCURSEL, s->aspect, 0);
    SendMessageW(u->vsync, BM_SETCHECK, s->vsync ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(u->full, BM_SETCHECK, s->fullscreen ? BST_CHECKED : BST_UNCHECKED, 0);
}

static void read_settings(Ui *u, VhSettings *s)
{
    LRESULT i = SendMessageW(u->scale, CB_GETCURSEL, 0, 0);
    LRESULT a = SendMessageW(u->aspect, CB_GETCURSEL, 0, 0);

    vh_settings_defaults(s);
    s->scale = vh_settings_scale_value(i == CB_ERR ? 0 : (int)i);
    s->aspect = (a == CB_ERR || a >= VH_ASPECT_COUNT) ? VH_ASPECT_FIT : (int)a;
    s->vsync = SendMessageW(u->vsync, BM_GETCHECK, 0, 0) == BST_CHECKED;
    s->fullscreen = SendMessageW(u->full, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

static void build_controls(Ui *u, HWND w)
{
    VhSettings s;
    HWND play;
    int i;

    add(u, w, L"STATIC", L"Resolution", 0, 16, 19, 110, 20, 0);
    u->scale = add(u, w, L"COMBOBOX", NULL, CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 130, 16, 294, 200,
                   IDC_SCALE);
    for (i = 0; i < vh_settings_scale_count(); i++)
        SendMessageW(u->scale, CB_ADDSTRING, 0, (LPARAM)vh_settings_scale_label(i));
    add(u, w, L"STATIC", L"Wide screens", 0, 16, 55, 110, 20, 0);
    u->aspect = add(u, w, L"COMBOBOX", NULL, CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 130, 52, 294, 200,
                    IDC_ASPECT);
    for (i = 0; i < VH_ASPECT_COUNT; i++)
        SendMessageW(u->aspect, CB_ADDSTRING, 0, (LPARAM)vh_settings_aspect_label(i));
    u->vsync = add(u, w, L"BUTTON", L"VSync: wait for the monitor (no tearing)", BS_AUTOCHECKBOX | WS_TABSTOP,
                   130, 88, 294, 22, IDC_VSYNC);
    u->full = add(u, w, L"BUTTON", L"Start in fullscreen (F11 switches in game)", BS_AUTOCHECKBOX | WS_TABSTOP,
                  130, 114, 294, 22, IDC_FULL);
    u->status = add(u, w, L"STATIC",
                    u->built ? L"The defaults are the original game."
                             : L"The game isn't built on this PC yet. Set it up in RecompLauncher "
                               L"(Easy Setup), then come back here.",
                    0, 16, 148, 408, 36, IDC_STATUS);
    add(u, w, L"BUTTON", L"Defaults", BS_PUSHBUTTON | WS_TABSTOP, 16, 194, 80, 28, IDC_DEFAULTS);
    add(u, w, L"BUTTON", L"Data folder", BS_PUSHBUTTON | WS_TABSTOP, 102, 194, 96, 28, IDC_FOLDER);
    play = add(u, w, L"BUTTON", L"Play", BS_DEFPUSHBUTTON | WS_TABSTOP, 258, 194, 80, 28, IDOK);
    add(u, w, L"BUTTON", L"Quit", BS_PUSHBUTTON | WS_TABSTOP, 344, 194, 80, 28, IDCANCEL);
    EnableWindow(play, u->built);

    vh_settings_load(u->ini, &s);
    show_settings(u, &s);
    SetFocus(u->built ? play : u->scale);
}

static LRESULT CALLBACK wnd_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    Ui *u = (Ui *)GetWindowLongPtrW(w, GWLP_USERDATA);

    switch (m) {
    case WM_CREATE:
        u = (Ui *)((CREATESTRUCTW *)lp)->lpCreateParams;
        SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)u);
        build_controls(u, w);
        return 0;
    case WM_COMMAND:
        if (!u) break;
        switch (LOWORD(wp)) {
        case IDOK: {
            VhSettings s;
            if (!u->built) return 0;
            read_settings(u, &s);
            CreateDirectoryW(u->data, NULL);
            if (vh_settings_save(u->ini, &s)) {
                SetWindowTextW(u->status, L"Couldn't save the settings file; playing with these settings anyway.");
            }
            u->result = 1;
            DestroyWindow(w);
            return 0;
        }
        case IDCANCEL:
            DestroyWindow(w);
            return 0;
        case IDC_DEFAULTS: {
            VhSettings s;
            vh_settings_defaults(&s);
            show_settings(u, &s);
            return 0;
        }
        case IDC_FOLDER:
            CreateDirectoryW(u->data, NULL);
            ShellExecuteW(w, L"open", u->data, NULL, NULL, SW_SHOWNORMAL);
            return 0;
        }
        break;
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    case WM_CLOSE:
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

int vh_options_window(const wchar_t *ini, const wchar_t *data, int built)
{
    WNDCLASSEXW wc;
    NONCLIENTMETRICSW ncm;
    RECT r;
    HDC dc;
    HWND w;
    MSG msg;
    Ui u;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

    memset(&u, 0, sizeof u);
    u.ini = ini;
    u.data = data;
    u.built = built;
    dc = GetDC(NULL);
    u.dpi = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96;
    if (dc) ReleaseDC(NULL, dc);
    if (u.dpi <= 0) u.dpi = 96;
    memset(&ncm, 0, sizeof ncm);
    ncm.cbSize = sizeof ncm;
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0))
        u.font = CreateFontIndirectW(&ncm.lfMessageFont);

    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"GabrielRecompOptions";
    RegisterClassExW(&wc);

    r.left = 0; r.top = 0; r.right = px(&u, 440); r.bottom = px(&u, 238);
    AdjustWindowRect(&r, style, FALSE);
    w = CreateWindowExW(0, wc.lpszClassName, L"Van Helsing \x2014 GabrielRecomp", style,
                        CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                        NULL, NULL, wc.hInstance, &u);
    if (!w) {
        if (u.font) DeleteObject(u.font);
        return 0;
    }
    ShowWindow(w, SW_SHOWDEFAULT);   /* honours the starter's show command (hidden in tests) */
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (IsDialogMessageW(w, &msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (u.font) DeleteObject(u.font);
    return u.result;
}
