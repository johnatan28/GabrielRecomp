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
#include "vh_menu_audio.h"
#include "vh_stub_resources.h"
#include <stdio.h>
#include <uxtheme.h>

#ifdef VH_OPTIONS_TEST
HWND vh_test_get_foreground_window(void);
void vh_test_set_foreground_window(HWND window);
#define GetForegroundWindow vh_test_get_foreground_window
#define WM_TEST_SET_FOREGROUND (WM_APP + 0x40)
#define WM_TEST_CREATE_MODAL (WM_APP + 0x41)
#define WM_TEST_START_MODAL_POLL (WM_APP + 0x42)
#define WM_TEST_STOP_MODAL_POLL (WM_APP + 0x43)
#endif

enum {
    IDC_SCALE = 101, IDC_ASPECT, IDC_VSYNC, IDC_FULL, IDC_DEFAULTS, IDC_FOLDER, IDC_STATUS,
    IDC_DISC, IDC_BROWSE_FILE, IDC_BROWSE_DIR, IDC_INSTALL, IDC_PROGRESS,
    IDC_LANGUAGE, IDC_AMBIENCE, IDC_EFFECTS, IDC_SAVE, IDT_MODAL_AUDIO_FOCUS = 0x5648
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
    HFONT font, title, subtitle;
    HBRUSH panel, input;
    HBITMAP backdrop;
    HICON crest;
    int contrast, active;
    VhSettings *play_settings;
    HWND scale, aspect, vsync, full, status, disc, file_btn, dir_btn, install, progress, play;
    HWND language, ambience, effects, hot;
} Ui;

enum { UI_W = 790, UI_H = 475 };
#define INK RGB(232, 220, 201)
#define BRASS RGB(218, 172, 112)
#define PANEL RGB(25, 23, 25)
#define INPUT RGB(38, 33, 35)

static int px(const Ui *u, int dip) { return MulDiv(dip, u->dpi, 96); }

static HWND add(Ui *u, HWND parent, const wchar_t *cls, const wchar_t *text, DWORD style,
                int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, px(u, x), px(u, y), px(u, w),
                             px(u, h), parent, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)u->font, TRUE);
    return c;
}

static LRESULT CALLBACK action_mouse(HWND c, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref)
{
    Ui *u = (Ui *)ref;
    if (m == WM_MOUSEMOVE && u->hot != c && IsWindowEnabled(c) && !(wp & MK_LBUTTON)) {
        TRACKMOUSEEVENT leave = { sizeof leave, TME_LEAVE, c, 0 };
        if (TrackMouseEvent(&leave)) {
            HWND old = u->hot;
            u->hot = c;
            if (old) InvalidateRect(old, NULL, FALSE);
            InvalidateRect(c, NULL, FALSE);
            if (GetFocus() != c) vh_menu_audio_cue(0);
        }
    } else if (m == WM_MOUSELEAVE || (m == WM_ENABLE && !wp) || m == WM_NCDESTROY) {
        if (u->hot == c) {
            u->hot = NULL;
            if (m != WM_NCDESTROY) InvalidateRect(c, NULL, FALSE);
        }
        if (m == WM_NCDESTROY) RemoveWindowSubclass(c, action_mouse, id);
    }
    return DefSubclassProc(c, m, wp, lp);
}

static HWND action(Ui *u, HWND w, const wchar_t *label, int x, int y, int width, int height, int id)
{
    HWND c = add(u, w, L"BUTTON", label,
                 WS_TABSTOP | BS_NOTIFY | (u->contrast ? BS_PUSHBUTTON : BS_OWNERDRAW),
                 x, y, width, height, id);
    if (c) SetWindowSubclass(c, action_mouse, 1, (DWORD_PTR)u);
    return c;
}

static void plate(HDC dc, RECT r, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}

static RECT box(const Ui *u, int x, int y, int right, int bottom)
{
    RECT r = { px(u, x), px(u, y), px(u, right), px(u, bottom) };
    return r;
}

static void engraved(const Ui *u, HDC dc, HFONT font, const wchar_t *text, COLORREF color,
                     int x, int y, int right, int bottom)
{
    RECT r = box(u, x, y, right, bottom);
    HGDIOBJ old = font ? SelectObject(dc, font) : NULL;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text, -1, &r, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    if (old) SelectObject(dc, old);
}

static int paint_backdrop(const Ui *u, HDC dc, const RECT *client)
{
    BITMAP image;
    HDC src;
    HGDIOBJ old;
    BOOL drawn = FALSE;

    if (!u->backdrop || GetObjectW(u->backdrop, sizeof image, &image) != sizeof image)
        return 0;
    src = CreateCompatibleDC(dc);
    if (!src)
        return 0;
    old = SelectObject(src, u->backdrop);
    if (old && old != HGDI_ERROR) {
        POINT origin;
        int mode = SetStretchBltMode(dc, HALFTONE);
        BOOL saved = SetBrushOrgEx(dc, 0, 0, &origin);
        drawn = StretchBlt(dc, 0, 0, client->right, client->bottom, src, 0, 0,
                           image.bmWidth, image.bmHeight, SRCCOPY);
        if (saved) SetBrushOrgEx(dc, origin.x, origin.y, NULL);
        if (mode) SetStretchBltMode(dc, mode);
        SelectObject(src, old);
    }
    DeleteDC(src);
    return drawn != FALSE;
}

static void header(const Ui *u, HWND w, HDC dc)
{
    const COLORREF base = u->contrast ? GetSysColor(COLOR_WINDOW) : RGB(21, 17, 20);
    const COLORREF rim = u->contrast ? GetSysColor(COLOR_WINDOWTEXT) : RGB(105, 76, 54);
    const COLORREF gold = u->contrast ? GetSysColor(COLOR_WINDOWTEXT) : BRASS;
    RECT client;
    GetClientRect(w, &client);
    if (!paint_backdrop(u, dc, &client)) {
        plate(dc, client, base);
        plate(dc, box(u, 212, 89, UI_W, UI_H), u->contrast ? base : PANEL);
        plate(dc, box(u, 0, 85, UI_W, 87), rim);
        plate(dc, box(u, 210, 87, 211, UI_H), rim);
    }
    engraved(u, dc, u->subtitle, L"G A B R I E L   /   R E C O M P", gold, 24, 13, 550, 34);
    engraved(u, dc, u->title, L"Van Helsing", u->contrast ? gold : INK, 22, 28, 565, 83);
    engraved(u, dc, u->subtitle, L"THE HUNTER'S LODGE", gold, 594, 34, 748, 55);
    engraved(u, dc, u->font, L"Original Xbox  /  Native PC", u->contrast ? gold : INK, 594, 53, 778, 77);
    engraved(u, dc, u->subtitle, L"H U N T E R ' S   M E N U", gold, 23, 112, 199, 134);
    engraved(u, dc, u->font, L"GabrielRecomp", u->contrast ? gold : INK, 23, 420, 203, 445);
    engraved(u, dc, u->font, L"Unofficial fan project", u->contrast ? gold : RGB(167, 150, 139), 23, 440, 202, 464);
    if (u->crest) DrawIconEx(dc, px(u, 528), px(u, 15), u->crest, px(u, 53), px(u, 53), 0, NULL, DI_NORMAL);
}

static void draw_action(const Ui *u, const DRAWITEMSTRUCT *d)
{
    RECT r = d->rcItem, label = r;
    wchar_t text[96];
    int focus = (d->itemState & ODS_FOCUS) != 0;
    int down = (d->itemState & ODS_SELECTED) != 0;
    int disabled = (d->itemState & ODS_DISABLED) != 0;
    int primary = d->CtlID == IDOK || d->CtlID == IDC_INSTALL;
    int hot = !disabled && d->hwndItem == u->hot;
    COLORREF fill = disabled ? RGB(31, 28, 30) : down ? RGB(93, 48, 37)
                   : hot ? RGB(69, 43, 41) : primary ? RGB(75, 37, 33) : RGB(42, 33, 36);
    COLORREF edge = (focus || hot) ? BRASS : disabled ? RGB(82, 63, 54) : RGB(142, 102, 69);
    HGDIOBJ old = u->font ? SelectObject(d->hDC, u->font) : NULL;
    const int p = px(u, 1);
    plate(d->hDC, r, fill);
    SetDCBrushColor(d->hDC, RGB(16, 11, 13));
    FrameRect(d->hDC, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    InflateRect(&r, -p, -p);
    SetDCBrushColor(d->hDC, edge);
    FrameRect(d->hDC, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    plate(d->hDC, (RECT){r.left + 3*p, r.top + p, r.right - 3*p, r.top + 2*p},
          down ? RGB(43, 24, 24) : RGB(77, 56, 47));
    plate(d->hDC, (RECT){r.left + p, r.bottom - 2*p, r.right - p, r.bottom - p}, RGB(26, 18, 21));
    GetWindowTextW(d->hwndItem, text, (int)(sizeof text / sizeof text[0]));
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, disabled ? RGB(155, 140, 134) : primary ? BRASS : INK);
    DrawTextW(d->hDC, text, -1, &label, DT_SINGLELINE | DT_VCENTER | DT_CENTER
              | ((d->itemState & ODS_NOACCEL) ? DT_HIDEPREFIX : 0));
    if (focus) {
        InflateRect(&r, -px(u, 3), -px(u, 3));
        DrawFocusRect(d->hDC, &r);
    }
    if (old) SelectObject(d->hDC, old);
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
    SendMessageW(u->language, CB_SETCURSEL, s->language, 0);
    SendMessageW(u->ambience, BM_SETCHECK, s->ambience ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(u->effects, BM_SETCHECK, s->effects ? BST_CHECKED : BST_UNCHECKED, 0);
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
    s->language = SendMessageW(u->language, CB_GETCURSEL, 0, 0) == VH_LANGUAGE_SPANISH
                ? VH_LANGUAGE_SPANISH : VH_LANGUAGE_DEFAULT;
    s->ambience = SendMessageW(u->ambience, BM_GETCHECK, 0, 0) == BST_CHECKED;
    s->effects = SendMessageW(u->effects, BM_GETCHECK, 0, 0) == BST_CHECKED;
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
    int i;
    HWND label;

    u->play = action(u, w, L"&Play Van Helsing", 23, 143, 166, 42, IDOK);
    action(u, w, L"&Save options", 23, 196, 166, 34, IDC_SAVE);
    action(u, w, L"&Restore defaults", 23, 237, 166, 34, IDC_DEFAULTS);
    action(u, w, L"&Data folder", 23, 278, 166, 34, IDC_FOLDER);
    action(u, w, L"&Quit", 23, 319, 166, 34, IDCANCEL);

    label = add(u, w, L"STATIC", L"01   DISC SETUP", 0, 236, 109, 525, 20, 0);
    SendMessageW(label, WM_SETFONT, (WPARAM)u->subtitle, FALSE);
    add(u, w, L"STATIC", L"Choose your Xbox disc image (.iso/.xiso) or extracted folder (VU-041).",
        0, 236, 132, 525, 21, 0);
    u->disc = add(u, w, L"EDIT", NULL, WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 236, 156, 525, 24, IDC_DISC);
    u->file_btn = action(u, w, L"Disc &image...", 236, 188, 115, 28, IDC_BROWSE_FILE);
    u->dir_btn = action(u, w, L"&Browse folder...", 361, 188, 129, 28, IDC_BROWSE_DIR);
    u->install = action(u, w, u->a->needs_update ? L"&Update" : L"I&nstall", 664, 188, 97, 28, IDC_INSTALL);
    u->progress = add(u, w, PROGRESS_CLASSW, NULL, 0, 236, 223, 525, 7, IDC_PROGRESS);
    SendMessageW(u->progress, PBM_SETRANGE32, 0, 1000);
    if (u->built)
        SendMessageW(u->progress, PBM_SETPOS, 1000, 0);
    u->status = add(u, w, L"STATIC",
                    u->built ? L"Ready to play. The default options keep the original game behavior."
                             : u->a->needs_update ? L"Update the game build to use this release. Your saves are kept."
                             : L"Install builds the game locally from your disc. Nothing is downloaded.",
                    0, 236, 235, 525, 30, IDC_STATUS);
    if (u->a->needs_update) {
        wchar_t retained[MAX_PATH * 2], xbe[MAX_PATH * 2];
        if (_snwprintf_s(retained, MAX_PATH * 2, _TRUNCATE, L"%s\\game", u->a->data) >= 0 &&
            _snwprintf_s(xbe, MAX_PATH * 2, _TRUNCATE, L"%s\\default.xbe", retained) >= 0 &&
            GetFileAttributesW(xbe) != INVALID_FILE_ATTRIBUTES)
            SetWindowTextW(u->disc, retained);
    }

    label = add(u, w, L"STATIC", L"02   DISPLAY", 0, 236, 278, 240, 20, 0);
    SendMessageW(label, WM_SETFONT, (WPARAM)u->subtitle, FALSE);
    add(u, w, L"STATIC", L"Internal resolution", 0, 236, 302, 237, 20, 0);
    u->scale = add(u, w, L"COMBOBOX", NULL, CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 236, 322, 249, 150,
                   IDC_SCALE);
    for (i = 0; i < vh_settings_scale_count(); i++)
        SendMessageW(u->scale, CB_ADDSTRING, 0, (LPARAM)vh_settings_scale_label(i));
    add(u, w, L"STATIC", L"Widescreen presentation", 0, 236, 351, 237, 20, 0);
    u->aspect = add(u, w, L"COMBOBOX", NULL, CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 236, 371, 249, 150,
                    IDC_ASPECT);
    for (i = 0; i < VH_ASPECT_COUNT; i++)
        SendMessageW(u->aspect, CB_ADDSTRING, 0, (LPARAM)vh_settings_aspect_label(i));
    u->vsync = add(u, w, L"BUTTON", L"VSync", BS_AUTOCHECKBOX | BS_NOTIFY | WS_TABSTOP,
                   236, 410, 249, 21, IDC_VSYNC);
    u->full = add(u, w, L"BUTTON", L"Start in fullscreen (F11 in game)", BS_AUTOCHECKBOX | BS_NOTIFY | WS_TABSTOP,
                  236, 433, 249, 21, IDC_FULL);

    label = add(u, w, L"STATIC", L"03   GAME & LAUNCHER", SS_NOPREFIX, 511, 278, 250, 20, 0);
    SendMessageW(label, WM_SETFONT, (WPARAM)u->subtitle, FALSE);
    add(u, w, L"STATIC", L"Game language", 0, 511, 302, 250, 20, 0);
    u->language = add(u, w, L"COMBOBOX", NULL, CBS_DROPDOWNLIST | WS_TABSTOP, 511, 322, 250, 100, IDC_LANGUAGE);
    SendMessageW(u->language, CB_ADDSTRING, 0, (LPARAM)L"Original (English)");
    SendMessageW(u->language, CB_ADDSTRING, 0, (LPARAM)L"Espa\x00F1" L"ol (Europe/Australia)");
    add(u, w, L"STATIC", L"Spanish requires the Europe/Australia disc.", 0, 511, 351, 250, 40, 0);
    u->ambience = add(u, w, L"BUTTON", L"Fireplace ambience", BS_AUTOCHECKBOX | BS_NOTIFY | WS_TABSTOP,
                      511, 410, 250, 21, IDC_AMBIENCE);
    u->effects = add(u, w, L"BUTTON", L"Menu sounds", BS_AUTOCHECKBOX | BS_NOTIFY | WS_TABSTOP,
                     511, 433, 250, 21, IDC_EFFECTS);
    if (!u->contrast) {
        /* The light visual style paints black checkbox labels itself. Let the
         * classic checkbox use our WM_CTLCOLORSTATIC palette instead. */
        SetWindowTheme(u->vsync, L"", L"");
        SetWindowTheme(u->full, L"", L"");
        SetWindowTheme(u->ambience, L"", L"");
        SetWindowTheme(u->effects, L"", L"");
    }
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

static int foreground_is_owned_by(HWND owner)
{
    HWND foreground = GetForegroundWindow();
    return foreground && GetAncestor(foreground, GA_ROOTOWNER) == owner;
}

static void start_modal_audio_poll(HWND window)
{
    SetTimer(window, IDT_MODAL_AUDIO_FOCUS, 250, NULL);
}

static void stop_modal_audio_poll(HWND window)
{
    KillTimer(window, IDT_MODAL_AUDIO_FOCUS);
}

static void sync_audio(const Ui *u)
{
    HWND window = GetParent(u->status);
    /* Keep menu audio while an owned modal picker is foreground. Its owner
     * stays disabled even after the user switches apps, so resample on
     * WM_ENTERIDLE and poll from the nested loop as a fallback. Setup itself
     * runs on a worker thread and does not silence the menu. */
    int active = u->active || (window && foreground_is_owned_by(window));
    vh_menu_audio_set(SendMessageW(u->ambience, BM_GETCHECK, 0, 0) == BST_CHECKED,
                      SendMessageW(u->effects, BM_GETCHECK, 0, 0) == BST_CHECKED,
                      active);
}

static int save_options(Ui *u, VhSettings *s)
{
    read_settings(u, s);
    CreateDirectoryW(u->a->data, NULL);
    if (vh_settings_save(u->a->ini, s)) {
        set_status(u, L"Could not save options. Check that the data folder is writable.");
        return 0;
    }
    set_status(u, L"Options saved.");
    return 1;
}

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
    BOOL selected;

    memset(&of, 0, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner = w;
    of.lpstrFilter = L"Xbox disc images (*.iso, *.xiso)\0*.iso;*.xiso\0All files (*.*)\0*.*\0";
    of.lpstrFile = path;
    of.nMaxFile = MAX_PATH * 2;
    of.lpstrTitle = L"Your Van Helsing disc image";
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    start_modal_audio_poll(w);
    selected = GetOpenFileNameW(&of);
    stop_modal_audio_poll(w);
    sync_audio(u);
    if (selected)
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
    start_modal_audio_poll(w);
    id = SHBrowseForFolderW(&bi);
    stop_modal_audio_poll(w);
    sync_audio(u);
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
    sync_audio(u);
    if (u->built)
        SetFocus(u->play);
}

static LRESULT CALLBACK wnd_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    Ui *u = (Ui *)GetWindowLongPtrW(w, GWLP_USERDATA);

    switch (m) {
#ifdef VH_OPTIONS_TEST
    case WM_TEST_SET_FOREGROUND:
        vh_test_set_foreground_window((HWND)lp);
        return 0;
    case WM_TEST_CREATE_MODAL:
        return (LRESULT)CreateWindowExW(0, L"STATIC", L"Test modal", WS_POPUP,
                                        0, 0, 1, 1, w, NULL, GetModuleHandleW(NULL), NULL);
    case WM_TEST_START_MODAL_POLL:
        start_modal_audio_poll(w);
        return 0;
    case WM_TEST_STOP_MODAL_POLL:
        stop_modal_audio_poll(w);
        return 0;
#endif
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
    case WM_ACTIVATE:
        if (u) {
            u->active = LOWORD(wp) != WA_INACTIVE && !HIWORD(wp);
            if (!u->active && u->hot) {
                InvalidateRect(u->hot, NULL, FALSE);
                u->hot = NULL;
            }
            sync_audio(u);
        }
        break;
    case WM_ENTERIDLE:
        if (u && wp == MSGF_DIALOGBOX) {
            sync_audio(u);
            return 0;
        }
        break;
    case WM_TIMER:
        if (u && wp == IDT_MODAL_AUDIO_FOCUS) {
            sync_audio(u);
            return 0;
        }
        break;
    case WM_COMMAND:
        if (!u) break;
        if ((HIWORD(wp) == BN_SETFOCUS || HIWORD(wp) == CBN_SELCHANGE
             || HIWORD(wp) == CBN_SETFOCUS) && lp) {
            vh_menu_audio_cue(0);
            return 0;
        }
        if (HIWORD(wp) != BN_CLICKED) return 0;
        switch (LOWORD(wp)) {
        case IDOK:
            if (!u->built || u->installing) return 0;
            if (!save_options(u, u->play_settings))
                fputs("[LAUNCH] Could not save settings.ini; using the selected options for this launch only.\n", stderr);
            u->result = 1;
            DestroyWindow(w);
            return 0;
        case IDC_SAVE: {
            VhSettings s;
            if (save_options(u, &s)) vh_menu_audio_cue(1);
            return 0;
        }
        case IDCANCEL:
            SendMessageW(w, WM_CLOSE, 0, 0);
            return 0;
        case IDC_DEFAULTS: {
            VhSettings s;
            vh_settings_defaults(&s);
            show_settings(u, &s);
            sync_audio(u);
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
            sync_audio(u);
            return 0;
        case IDC_AMBIENCE:
        case IDC_EFFECTS:
            sync_audio(u);
            vh_menu_audio_cue(1);
            return 0;
        case IDC_FULL:
        case IDC_VSYNC:
            vh_menu_audio_cue(1);
            return 0;
        }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        if (u) header(u, w, dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_PRINTCLIENT:
        if (u) header(u, w, (HDC)wp);
        return 0;
    case WM_DRAWITEM:
        if (u && ((const DRAWITEMSTRUCT *)lp)->CtlType == ODT_BUTTON) {
            draw_action(u, (const DRAWITEMSTRUCT *)lp);
            return TRUE;
        }
        break;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        if (u && u->panel) {
            SetTextColor((HDC)wp, INK);
            SetBkColor((HDC)wp, PANEL);
            return (LRESULT)u->panel;
        }
        break;
    case WM_CTLCOLOREDIT:
        if (u && u->input) {
            SetTextColor((HDC)wp, INK);
            SetBkColor((HDC)wp, INPUT);
            return (LRESULT)u->input;
        }
        break;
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
        vh_menu_audio_close();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

int vh_options_window(const VhWindowArgs *args, VhSettings *play_settings)
{
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES };
    WNDCLASSEXW wc;
    NONCLIENTMETRICSW ncm;
    RECT r;
    HDC dc;
    HWND w;
    MSG msg;
    Ui u;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    HIGHCONTRASTW hc = { sizeof hc, 0, NULL };
    HRESULT com;

    InitCommonControlsEx(&icc);
    com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    memset(&u, 0, sizeof u);
    u.a = args;
    u.play_settings = play_settings;
    u.built = args->built;
    dc = GetDC(NULL);
    u.dpi = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96;
    if (dc) ReleaseDC(NULL, dc);
    if (u.dpi <= 0) u.dpi = 96;
    memset(&ncm, 0, sizeof ncm);
    ncm.cbSize = sizeof ncm;
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0))
        u.font = CreateFontIndirectW(&ncm.lfMessageFont);
    u.title = CreateFontW(-px(&u, 44), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                          0, 0, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Georgia");
    u.subtitle = CreateFontW(-px(&u, 13), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                             0, 0, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    u.contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0)
               && (hc.dwFlags & HCF_HIGHCONTRASTON);
    if (!u.contrast) {
        u.panel = CreateSolidBrush(PANEL);
        u.input = CreateSolidBrush(INPUT);
        u.backdrop = (HBITMAP)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDB_LODGE),
                                         IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION);
        u.crest = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_GABRIEL),
                                   IMAGE_ICON, px(&u, 64), px(&u, 64), LR_SHARED);
    }

    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(IDI_GABRIEL));
    wc.hIconSm = (HICON)LoadImageW(wc.hInstance, MAKEINTRESOURCEW(IDI_GABRIEL), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    wc.lpszClassName = L"GabrielRecompOptions";
    RegisterClassExW(&wc);

    r.left = 0; r.top = 0; r.right = px(&u, UI_W); r.bottom = px(&u, UI_H);
    AdjustWindowRect(&r, style, FALSE);
    w = CreateWindowExW(0, wc.lpszClassName, L"Van Helsing \x2014 GabrielRecomp", style,
                        CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                        NULL, NULL, wc.hInstance, &u);
    if (w) {
        ShowWindow(w, SW_SHOWDEFAULT);   /* honours the starter's show command (hidden in tests) */
        while (GetMessageW(&msg, NULL, 0, 0) > 0) {
            DWORD_PTR ref;
            /* Owner-draw buttons can otherwise send Enter to the default Play action. */
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN
                && msg.hwnd && GetParent(msg.hwnd) == w
                && GetWindowSubclass(msg.hwnd, action_mouse, 1, &ref)) {
                if (!(msg.lParam & 0x40000000) && IsWindowEnabled(msg.hwnd))
                    SendMessageW(w, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(msg.hwnd), BN_CLICKED), (LPARAM)msg.hwnd);
                continue;
            }
            if (IsDialogMessageW(w, &msg))
                continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (u.font) DeleteObject(u.font);
    if (u.title) DeleteObject(u.title);
    if (u.subtitle) DeleteObject(u.subtitle);
    if (u.panel) DeleteObject(u.panel);
    if (u.input) DeleteObject(u.input);
    if (u.backdrop) DeleteObject(u.backdrop);
    if (SUCCEEDED(com)) CoUninitialize();
    return u.result;
}
