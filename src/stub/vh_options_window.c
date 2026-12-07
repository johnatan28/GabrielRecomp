#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "vh_options_window.h"
#include "vh_proc.h"
#include "vh_settings.h"

enum {
    IDC_SCALE = 101, IDC_ASPECT, IDC_VSYNC, IDC_FULL, IDC_DEFAULTS, IDC_FOLDER, IDC_STATUS,
    IDC_DISC, IDC_BROWSE_FILE, IDC_BROWSE_DIR, IDC_INSTALL, IDC_PROGRESS
};

/* Messages from the setup thread. lParam: a malloc'ed PrepLine the window frees. */
#define WM_PREP_LINE (WM_APP + 1)
#define WM_PREP_DONE (WM_APP + 2)   /* wParam: the setup step's exit code */

enum { LINE_PROGRESS, LINE_WRONG_INPUT, LINE_OTHER };

typedef struct {
    int kind, permille;
    wchar_t text[512];
} PrepLine;

typedef struct {
    HWND w;
    VhChild child;
} PrepJob;

typedef struct {
    const VhWindowArgs *a;
    int built, installing, result, dpi, got_wrong_input;
    HFONT font;
    HWND scale, aspect, vsync, full, status, disc, file_btn, dir_btn, install, progress, play;
} Ui;

#define OPT_Y 132   /* the options part starts below the install part */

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

/* Install controls on only while nothing is built and nothing is running. */
static void update_controls(Ui *u)
{
    BOOL pick = !u->built && !u->installing;
    EnableWindow(u->disc, pick);
    EnableWindow(u->file_btn, pick);
    EnableWindow(u->dir_btn, pick);
    EnableWindow(u->install, pick);
    EnableWindow(u->play, u->built && !u->installing);
}

static void build_controls(Ui *u, HWND w)
{
    VhSettings s;
    int i, y = OPT_Y;

    add(u, w, L"STATIC", L"Your Van Helsing disc (VU-041): an .iso / .xiso image, or the folder with its files",
        0, 16, 12, 408, 20, 0);
    u->disc = add(u, w, L"EDIT", NULL, WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 16, 34, 408, 23, IDC_DISC);
    u->file_btn = add(u, w, L"BUTTON", L"Disc image...", BS_PUSHBUTTON | WS_TABSTOP, 16, 64, 104, 28,
                      IDC_BROWSE_FILE);
    u->dir_btn = add(u, w, L"BUTTON", L"Folder...", BS_PUSHBUTTON | WS_TABSTOP, 126, 64, 90, 28, IDC_BROWSE_DIR);
    u->install = add(u, w, L"BUTTON", L"Install", BS_PUSHBUTTON | WS_TABSTOP, 344, 64, 80, 28, IDC_INSTALL);
    u->progress = add(u, w, PROGRESS_CLASSW, NULL, 0, 16, 100, 408, 14, IDC_PROGRESS);
    SendMessageW(u->progress, PBM_SETRANGE32, 0, 1000);
    if (u->built)
        SendMessageW(u->progress, PBM_SETPOS, 1000, 0);
    add(u, w, L"STATIC", NULL, SS_ETCHEDHORZ, 16, 122, 408, 2, 0);

    add(u, w, L"STATIC", L"Resolution", 0, 16, y + 3, 110, 20, 0);
    u->scale = add(u, w, L"COMBOBOX", NULL, CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 130, y, 294, 200,
                   IDC_SCALE);
    for (i = 0; i < vh_settings_scale_count(); i++)
        SendMessageW(u->scale, CB_ADDSTRING, 0, (LPARAM)vh_settings_scale_label(i));
    add(u, w, L"STATIC", L"Wide screens", 0, 16, y + 39, 110, 20, 0);
    u->aspect = add(u, w, L"COMBOBOX", NULL, CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 130, y + 36, 294, 200,
                    IDC_ASPECT);
    for (i = 0; i < VH_ASPECT_COUNT; i++)
        SendMessageW(u->aspect, CB_ADDSTRING, 0, (LPARAM)vh_settings_aspect_label(i));
    u->vsync = add(u, w, L"BUTTON", L"VSync: wait for the monitor (no tearing)", BS_AUTOCHECKBOX | WS_TABSTOP,
                   130, y + 72, 294, 22, IDC_VSYNC);
    u->full = add(u, w, L"BUTTON", L"Start in fullscreen (F11 switches in game)", BS_AUTOCHECKBOX | WS_TABSTOP,
                  130, y + 98, 294, 22, IDC_FULL);
    u->status = add(u, w, L"STATIC",
                    u->built ? L"The game is installed. The default options are the original game."
                             : L"Choose your disc and press Install. The game is built on this PC from your "
                               L"copy (about 5 minutes); nothing is downloaded.",
                    0, 16, y + 132, 408, 36, IDC_STATUS);
    add(u, w, L"BUTTON", L"Defaults", BS_PUSHBUTTON | WS_TABSTOP, 16, y + 178, 80, 28, IDC_DEFAULTS);
    add(u, w, L"BUTTON", L"Data folder", BS_PUSHBUTTON | WS_TABSTOP, 102, y + 178, 96, 28, IDC_FOLDER);
    u->play = add(u, w, L"BUTTON", L"Play", BS_DEFPUSHBUTTON | WS_TABSTOP, 258, y + 178, 80, 28, IDOK);
    add(u, w, L"BUTTON", L"Quit", BS_PUSHBUTTON | WS_TABSTOP, 344, y + 178, 80, 28, IDCANCEL);
    update_controls(u);
    DragAcceptFiles(w, !u->built);

    vh_settings_load(u->a->ini, &s);
    show_settings(u, &s);
    SetFocus(u->built ? u->play : u->file_btn);
}

/* -- the setup step, on its own thread ------------------------------------- */

static void post_line(HWND w, const char *line)
{
    PrepLine *l = (PrepLine *)calloc(1, sizeof *l);
    const char *text = line;

    if (!l)
        return;
    l->kind = LINE_OTHER;
    if (strncmp(line, "progress ", 9) == 0) {
        char *end;
        double f = strtod(line + 9, &end);
        if (end != line + 9) {
            l->kind = LINE_PROGRESS;
            l->permille = f < 0 ? 0 : f > 1 ? 1000 : (int)(f * 1000.0 + 0.5);
            text = *end == ' ' ? end + 1 : end;
        }
    } else if (strncmp(line, "wrong-input ", 12) == 0) {
        const char *sp = strchr(line + 12, ' ');      /* skip the field name */
        l->kind = LINE_WRONG_INPUT;
        text = sp ? sp + 1 : line + 12;
    }
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, l->text, 512))
        l->text[0] = 0;
    l->text[511] = 0;
    if (!PostMessageW(w, WM_PREP_LINE, 0, (LPARAM)l))
        free(l);
}

static DWORD WINAPI prep_thread(void *arg)
{
    PrepJob *job = (PrepJob *)arg;
    char buf[4096], line[1024];
    size_t len = 0;
    DWORD got, i;
    int rc;

    /* O(bytes of output): each byte is looked at once; a line longer than
     * the buffer is cut, not grown. */
    while (ReadFile(job->child.out, buf, sizeof buf, &got, NULL) && got) {
        for (i = 0; i < got; i++) {
            char c = buf[i];
            if (c == '\n') {
                if (len && line[len - 1] == '\r')
                    len--;
                line[len] = 0;
                post_line(job->w, line);
                len = 0;
            } else if (len + 1 < sizeof line) {
                line[len++] = c;
            }
        }
    }
    if (len) {
        line[len] = 0;
        post_line(job->w, line);
    }
    rc = vh_child_finish(&job->child);
    PostMessageW(job->w, WM_PREP_DONE, (WPARAM)rc, 0);
    free(job);
    return 0;
}

static int is_full_path(const wchar_t *p)
{
    return (iswalpha(p[0]) && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/'))
        || (p[0] == L'\\' && p[1] == L'\\');
}

static void set_status(Ui *u, const wchar_t *text) { SetWindowTextW(u->status, text); }

static void start_install(Ui *u, HWND w)
{
    static wchar_t disc[MAX_PATH * 2], app[MAX_PATH * 2], cmd[VH_CMD_MAX];
    PrepJob *job;
    HANDLE t;
    int n = GetWindowTextW(u->disc, disc, MAX_PATH * 2);

    while (n > 0 && (disc[n - 1] == L'\\' || disc[n - 1] == L'/' || disc[n - 1] == L' '))
        disc[--n] = 0;                                  /* "D:\Van Helsing\" -> the folder */
    if (n == 0 || !is_full_path(disc)) {
        set_status(u, L"Choose your disc first: the .iso / .xiso image or the folder with the disc files.");
        return;
    }
    if (GetFileAttributesW(disc) == INVALID_FILE_ATTRIBUTES) {
        set_status(u, L"That disc image or folder doesn't exist. Check the path.");
        return;
    }
    if (vh_prepare_cmd(app, cmd, VH_CMD_MAX, u->a->dir, disc, u->a->data)) {
        set_status(u, L"That path is too long.");
        return;
    }
    job = (PrepJob *)calloc(1, sizeof *job);
    if (!job)
        return;
    job->w = w;
    CreateDirectoryW(u->a->data, NULL);
    if (vh_child_start(&job->child, app, cmd, 1, 1)) {
        free(job);
        set_status(u, L"This release is incomplete (runtime\\python is missing). Download it again.");
        return;
    }
    t = CreateThread(NULL, 0, prep_thread, job, 0, NULL);
    if (!t) {
        TerminateProcess(job->child.process, 1);
        vh_child_finish(&job->child);
        free(job);
        return;
    }
    CloseHandle(t);
    u->installing = 1;
    u->got_wrong_input = 0;
    SendMessageW(u->progress, PBM_SETPOS, 0, 0);
    set_status(u, L"Checking your copy...");
    update_controls(u);
}

static void browse_file(Ui *u, HWND w)
{
    wchar_t path[MAX_PATH * 2] = L"";
    OPENFILENAMEW of;

    memset(&of, 0, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner = w;
    of.lpstrFilter = L"Xbox disc images (*.iso, *.xiso)\0*.iso;*.xiso\0All files (*.*)\0*.*\0";
    of.lpstrFile = path;
    of.nMaxFile = MAX_PATH * 2;
    of.lpstrTitle = L"Your Van Helsing disc image";
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&of))
        SetWindowTextW(u->disc, path);
}

static void browse_dir(Ui *u, HWND w)
{
    wchar_t path[MAX_PATH];
    BROWSEINFOW bi;
    PIDLIST_ABSOLUTE id;

    memset(&bi, 0, sizeof bi);
    bi.hwndOwner = w;
    bi.lpszTitle = L"The folder with the disc files (default.xbe, media, ...)";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_NONEWFOLDERBUTTON;
    id = SHBrowseForFolderW(&bi);
    if (id) {
        if (SHGetPathFromIDListW(id, path))
            SetWindowTextW(u->disc, path);
        CoTaskMemFree(id);
    }
}

static void prep_done(Ui *u, int rc)
{
    wchar_t msg[256];

    u->installing = 0;
    if (rc == 0) {
        u->built = 1;
        SendMessageW(u->progress, PBM_SETPOS, 1000, 0);
        set_status(u, L"Ready to play. Choose your options and press Play.");
        DragAcceptFiles(GetParent(u->status), FALSE);
    } else if (!(rc == 2 && u->got_wrong_input)) {   /* a wrong copy: its reason is shown already */
        _snwprintf_s(msg, 256, _TRUNCATE,
                     L"The setup stopped (code %d). Details: logs\\prepare.log in the data folder.", rc);
        set_status(u, msg);
    }
    update_controls(u);
    if (u->built)
        SetFocus(u->play);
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
    case WM_PREP_LINE: {
        PrepLine *l = (PrepLine *)lp;
        if (u && l) {
            if (l->kind == LINE_PROGRESS) {
                SendMessageW(u->progress, PBM_SETPOS, l->permille, 0);
                if (!u->got_wrong_input)
                    set_status(u, l->text);
            } else if (l->kind == LINE_WRONG_INPUT) {
                u->got_wrong_input = 1;
                set_status(u, l->text);
            }
        }
        free(l);
        return 0;
    }
    case WM_PREP_DONE:
        if (u) prep_done(u, (int)wp);
        return 0;
    case WM_DROPFILES: {
        wchar_t path[MAX_PATH * 2];
        if (u && !u->built && !u->installing && DragQueryFileW((HDROP)wp, 0, path, MAX_PATH * 2))
            SetWindowTextW(u->disc, path);
        DragFinish((HDROP)wp);
        return 0;
    }
    case WM_COMMAND:
        if (!u) break;
        switch (LOWORD(wp)) {
        case IDOK: {
            VhSettings s;
            if (!u->built || u->installing) return 0;
            read_settings(u, &s);
            CreateDirectoryW(u->a->data, NULL);
            if (vh_settings_save(u->a->ini, &s))
                set_status(u, L"Couldn't save the settings file; playing with these settings anyway.");
            u->result = 1;
            DestroyWindow(w);
            return 0;
        }
        case IDCANCEL:
            SendMessageW(w, WM_CLOSE, 0, 0);
            return 0;
        case IDC_DEFAULTS: {
            VhSettings s;
            vh_settings_defaults(&s);
            show_settings(u, &s);
            return 0;
        }
        case IDC_FOLDER:
            CreateDirectoryW(u->a->data, NULL);
            ShellExecuteW(w, L"open", u->a->data, NULL, NULL, SW_SHOWNORMAL);
            return 0;
        case IDC_BROWSE_FILE:
            if (!u->built && !u->installing) browse_file(u, w);
            return 0;
        case IDC_BROWSE_DIR:
            if (!u->built && !u->installing) browse_dir(u, w);
            return 0;
        case IDC_INSTALL:
            if (!u->built && !u->installing) start_install(u, w);
            return 0;
        }
        break;
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    case WM_CLOSE:
        /* Closing mid-install ends the setup step too (its job dies with us);
         * the next Install starts over safely, prepared.json is written last. */
        if (u && u->installing
            && MessageBoxW(w, L"The game is still being installed. Stop and quit?", L"GabrielRecomp",
                           MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
            return 0;
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

int vh_options_window(const VhWindowArgs *args)
{
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES };
    WNDCLASSEXW wc;
    NONCLIENTMETRICSW ncm;
    RECT r;
    HDC dc;
    HWND w;
    MSG msg;
    Ui u;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

    InitCommonControlsEx(&icc);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);   /* the folder picker */
    memset(&u, 0, sizeof u);
    u.a = args;
    u.built = args->built;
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

    r.left = 0; r.top = 0; r.right = px(&u, 440); r.bottom = px(&u, OPT_Y + 222);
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
