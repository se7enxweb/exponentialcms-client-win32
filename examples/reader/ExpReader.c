/*
 * ExpReader - a tiny Win32 reader for an Exponential installation.
 *
 *   ExpReader [url] [location]        (location defaults to 2, the content root)
 *
 * The window lists the children of a location; selecting one shows its title and text (its string and rich text
 * fields) beside the list. Enter or a double click opens an item's children when it has any; Backspace (or Up) goes
 * back. Classic Win32 and common controls only (ListView, edit, status bar), so the same program runs from Windows
 * 2000 (the legacy build) and Windows 7 (WinHTTP) to Windows 11. The network runs on a worker thread.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exponential/exp_client.h"

#define IDC_URL 101
#define IDC_LOCATION 102
#define IDC_UP 103
#define IDC_LIST 104
#define IDC_TEXT 105
#define IDC_STATUS 106
#define WM_APP_LOADED (WM_APP + 1)
#define MAX_DEPTH 64
#define WIDEN2(x) L##x
#define WIDEN(x) WIDEN2(x)

enum { JOB_OPEN, JOB_BACK, JOB_ENTER };

typedef struct {
    ExpClient *client;
    long location;
    int kind;
    HWND window;
} Job;

typedef struct {
    ExpContentPage *page;
    long location;
    int kind;
    char error[256];
} Result;

static HWND g_window, g_url, g_location, g_open, g_up, g_list, g_text, g_status;
static ExpClient *g_client = NULL;
static ExpContentPage *g_page = NULL;
static long g_history[MAX_DEPTH];
static int g_depth = 0;           /* g_history[g_depth - 1] is the location shown */
static volatile LONG g_busy = 0;
static HFONT g_font = NULL;

/* ------------------------------------------------------------------ text */

static WCHAR *wide(const char *utf8)
{
    int n;
    WCHAR *w;

    if (utf8 == NULL) {
        utf8 = "";
    }
    n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    w = (WCHAR *) malloc((size_t) (n > 0 ? n : 1) * sizeof(WCHAR));
    if (w == NULL) {
        return NULL;
    }
    w[0] = 0;
    if (n > 0) {
        MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, n);
    }
    return w;
}

static char *narrow(const WCHAR *w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = (char *) malloc((size_t) (n > 0 ? n : 1));

    if (s == NULL) {
        return NULL;
    }
    s[0] = '\0';
    if (n > 0) {
        WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    }
    return s;
}

/* A growing UTF-8 text with \r\n line ends, for the edit control. */
typedef struct {
    char *s;
    size_t len, cap;
} Text;

static void text_add(Text *t, const char *piece)
{
    const char *p;
    char *grown;

    if (piece == NULL) {
        return;
    }
    for (p = piece; *p != '\0'; p++) {
        if (t->len + 3 > t->cap) {
            t->cap = t->cap == 0 ? 4096 : t->cap * 2;
            grown = (char *) realloc(t->s, t->cap);
            if (grown == NULL) {
                return;
            }
            t->s = grown;
        }
        if (*p == '\n' && (p == piece || p[-1] != '\r')) {
            t->s[t->len++] = '\r';
        }
        t->s[t->len++] = *p;
        t->s[t->len] = '\0';
    }
}

static void set_status(const char *utf8)
{
    WCHAR *w = wide(utf8);

    if (w != NULL) {
        SendMessageW(g_status, SB_SETTEXTW, 0, (LPARAM) w);
        free(w);
    }
}

/* The title and text of an item into the edit control. */
static void show_item(const ExpContent *c)
{
    Text t = { NULL, 0, 0 };
    const ExpJson *f;
    const char *s;
    char line[160];
    WCHAR *w;

    text_add(&t, c->name);
    text_add(&t, "\n");
    sprintf(line, "%.60s, content %ld", c->class_name != NULL ? c->class_name : "", c->id);
    text_add(&t, line);
    if (c->location != NULL) {
        sprintf(line, ", location %ld", c->location->id);
        text_add(&t, line);
    }
    text_add(&t, "\n");
    if (c->url != NULL) {
        text_add(&t, c->url);
        text_add(&t, "\n");
    }
    for (f = c->fields != NULL ? c->fields->child : NULL; f != NULL; f = f->next) {
        s = NULL;
        if (f->type == EXP_JSON_STRING) {
            s = f->string;
        } else if (f->type == EXP_JSON_OBJECT) {
            s = exp_json_string(exp_json_get(f, "text"), NULL);   /* a rich text field */
        }
        if (s != NULL && s[0] != '\0') {
            text_add(&t, "\n");
            text_add(&t, f->key);
            text_add(&t, ":\n");
            text_add(&t, s);
            text_add(&t, "\n");
        }
    }
    w = wide(t.s);
    SetWindowTextW(g_text, w != NULL ? w : L"");
    free(w);
    free(t.s);
}

/* ------------------------------------------------------------------ the list */

static void fill_list(void)
{
    LVITEMW item;
    WCHAR *w;
    char number[24];
    long i;

    SendMessageW(g_list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_list);
    for (i = 0; g_page != NULL && i < g_page->items_count; i++) {
        const ExpContent *c = g_page->items[i];
        memset(&item, 0, sizeof(item));
        item.mask = LVIF_TEXT | LVIF_PARAM;
        item.iItem = (int) i;
        item.lParam = (LPARAM) i;
        w = wide(c->name);
        item.pszText = w != NULL ? w : (WCHAR *) L"";
        SendMessageW(g_list, LVM_INSERTITEMW, 0, (LPARAM) &item);
        free(w);
        w = wide(c->class_identifier);
        item.mask = LVIF_TEXT;
        item.iSubItem = 1;
        item.pszText = w != NULL ? w : (WCHAR *) L"";
        SendMessageW(g_list, LVM_SETITEMW, 0, (LPARAM) &item);
        free(w);
        sprintf(number, "%ld", c->location != NULL ? c->location->id : c->main_location_id);
        w = wide(number);
        item.iSubItem = 2;
        item.pszText = w != NULL ? w : (WCHAR *) L"";
        SendMessageW(g_list, LVM_SETITEMW, 0, (LPARAM) &item);
        free(w);
    }
    SendMessageW(g_list, WM_SETREDRAW, TRUE, 0);
    SetWindowTextW(g_text, L"");
    EnableWindow(g_up, g_depth > 1);
}

static const ExpContent *selected(void)
{
    int i = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);

    if (g_page == NULL || i < 0 || i >= g_page->items_count) {
        return NULL;
    }
    return g_page->items[i];
}

/* ------------------------------------------------------------------ the network, on a worker thread */

static DWORD WINAPI worker(LPVOID arg)
{
    Job *job = (Job *) arg;
    Result *r = (Result *) calloc(1, sizeof(Result));

    if (r != NULL) {
        r->location = job->location;
        r->kind = job->kind;
        r->page = exp_list_children(job->client, job->location, NULL, NULL, 200, EXP_UNSET, NULL, NULL, NULL, NULL,
                                    EXP_UNSET, NULL);
        if (r->page == NULL) {
            strncpy(r->error, exp_client_error(job->client), sizeof(r->error) - 1);
        }
    }
    PostMessageW(job->window, WM_APP_LOADED, 0, (LPARAM) r);
    free(job);
    return 0;
}

static void start(long location, int kind)
{
    Job *job;
    HANDLE thread;
    char message[64];

    if (g_client == NULL || InterlockedExchange(&g_busy, 1) != 0) {
        return;
    }
    job = (Job *) malloc(sizeof(Job));
    if (job == NULL) {
        g_busy = 0;
        return;
    }
    job->client = g_client;
    job->location = location;
    job->kind = kind;
    job->window = g_window;
    sprintf(message, "Loading location %ld ...", location);
    set_status(message);
    thread = CreateThread(NULL, 0, worker, job, 0, NULL);
    if (thread == NULL) {
        free(job);
        g_busy = 0;
        set_status("could not start a thread");
        return;
    }
    CloseHandle(thread);
}

static void loaded(Result *r)
{
    char message[320];

    g_busy = 0;
    if (r == NULL) {
        set_status("out of memory");
        return;
    }
    if (r->page == NULL) {
        sprintf(message, "Location %ld: %.250s", r->location, r->error);
        set_status(message);
    } else if (r->kind == JOB_ENTER && r->page->items_count == 0) {
        exp_free(r->page);   /* no children: the item's text is already shown */
        set_status("This item has no children.");
    } else {
        if (r->kind == JOB_BACK) {
            g_depth--;
        } else if (r->kind == JOB_ENTER && g_depth < MAX_DEPTH) {
            g_history[g_depth++] = r->location;
        } else if (r->kind == JOB_OPEN) {
            g_depth = 1;
            g_history[0] = r->location;
        }
        exp_free(g_page);
        g_page = r->page;
        fill_list();
        sprintf(message, "Location %ld: %ld of %ld children%s", r->location, g_page->items_count, g_page->total,
                g_depth > 1 ? " - Backspace goes back" : "");
        set_status(message);
        SetFocus(g_list);
        if (g_page->items_count > 0) {
            ListView_SetItemState(g_list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        }
    }
    free(r);
}

/* The address and location fields: a new client, the location's children. */
static void open_site(void)
{
    WCHAR wurl[512], wloc[32];
    char *url;
    ExpClient *client;

    if (g_busy) {
        return;
    }
    GetWindowTextW(g_url, wurl, 512);
    GetWindowTextW(g_location, wloc, 32);
    url = narrow(wurl);
    client = url != NULL ? exp_client_new(url) : NULL;
    free(url);
    if (client == NULL) {
        set_status("Not an http:// or https:// address.");
        return;
    }
    if (getenv("EXP_API_KEY") != NULL) {
        exp_client_set_api_key(client, getenv("EXP_API_KEY"));
    }
    if (getenv("EXP_SITEACCESS") != NULL) {
        exp_client_set_siteaccess(client, getenv("EXP_SITEACCESS"));
    }
    exp_client_free(g_client);
    g_client = client;
    start(wcstol(wloc, NULL, 10) > 0 ? wcstol(wloc, NULL, 10) : 2, JOB_OPEN);
}

static void enter_item(void)
{
    const ExpContent *c = selected();

    if (c != NULL && c->location != NULL) {
        start(c->location->id, JOB_ENTER);
    } else if (c != NULL && c->main_location_id != EXP_UNSET) {
        start(c->main_location_id, JOB_ENTER);
    }
}

static void go_back(void)
{
    if (g_depth > 1) {
        start(g_history[g_depth - 2], JOB_BACK);
    }
}

/* ------------------------------------------------------------------ the window */

static HWND control(const WCHAR *cls, const WCHAR *text, DWORD style, DWORD ex, int id)
{
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_window,
                             (HMENU) (INT_PTR) id, GetModuleHandleW(NULL), NULL);
    SendMessageW(h, WM_SETFONT, (WPARAM) g_font, TRUE);
    return h;
}

static void layout(int w, int h)
{
    RECT sr;
    int top = 8, row = 24, sh, list_w;

    SendMessageW(g_status, WM_SIZE, 0, 0);
    GetWindowRect(g_status, &sr);
    sh = sr.bottom - sr.top;
    MoveWindow(g_url, 8, top, w - 8 - 8 - 60 - 8 - 70 - 8 - 70 - 8, row, TRUE);
    MoveWindow(g_location, w - 8 - 70 - 8 - 70 - 8 - 60, top, 60, row, TRUE);
    MoveWindow(g_open, w - 8 - 70 - 8 - 70, top, 70, row, TRUE);
    MoveWindow(g_up, w - 8 - 70, top, 70, row, TRUE);
    list_w = w * 2 / 5;
    MoveWindow(g_list, 8, top + row + 8, list_w - 8, h - (top + row + 8) - sh - 8, TRUE);
    MoveWindow(g_text, list_w + 8, top + row + 8, w - list_w - 16, h - (top + row + 8) - sh - 8, TRUE);
}

static void create_controls(HWND hwnd)
{
    LVCOLUMNW col;
    NONCLIENTMETRICSW ncm;

    g_window = hwnd;
    memset(&ncm, 0, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
#if defined(WINVER) && WINVER >= 0x0600
    ncm.cbSize -= sizeof(ncm.iPaddedBorderWidth);   /* the Windows 2000/XP size works everywhere */
#endif
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, ncm.cbSize, &ncm, 0)) {
        g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    }
    if (g_font == NULL) {
        g_font = (HFONT) GetStockObject(DEFAULT_GUI_FONT);
    }
    g_url = control(L"EDIT", L"https://", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_URL);
    g_location = control(L"EDIT", L"2", WS_TABSTOP | ES_NUMBER, WS_EX_CLIENTEDGE, IDC_LOCATION);
    g_open = control(L"BUTTON", L"&Open", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, IDOK);
    g_up = control(L"BUTTON", L"&Up", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_UP);
    g_list = control(WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, WS_EX_CLIENTEDGE,
                     IDC_LIST);
    ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT);
    memset(&col, 0, sizeof(col));
    col.mask = LVCF_TEXT | LVCF_WIDTH;
    col.cx = 220;
    col.pszText = (WCHAR *) L"Name";
    SendMessageW(g_list, LVM_INSERTCOLUMNW, 0, (LPARAM) &col);
    col.cx = 110;
    col.pszText = (WCHAR *) L"Class";
    SendMessageW(g_list, LVM_INSERTCOLUMNW, 1, (LPARAM) &col);
    col.cx = 70;
    col.pszText = (WCHAR *) L"Location";
    SendMessageW(g_list, LVM_INSERTCOLUMNW, 2, (LPARAM) &col);
    g_text = control(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                     WS_EX_CLIENTEDGE, IDC_TEXT);
    g_status = control(STATUSCLASSNAMEW, L"Enter a site address and a location, then Open.", 0, 0, IDC_STATUS);
    EnableWindow(g_up, FALSE);
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        create_controls(hwnd);
        return 0;
    case WM_SIZE:
        layout(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            /* Enter: in the list it opens the item, elsewhere the site */
            if (GetFocus() == g_list) {
                enter_item();
            } else {
                open_site();
            }
        } else if (LOWORD(wp) == IDC_UP) {
            go_back();
        }
        return 0;
    case WM_NOTIFY: {
        NMHDR *n = (NMHDR *) lp;
        if (n->idFrom == IDC_LIST) {
            if (n->code == LVN_ITEMCHANGED) {
                NMLISTVIEW *lv = (NMLISTVIEW *) lp;
                if ((lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED) && selected() != NULL) {
                    show_item(selected());
                }
            } else if (n->code == NM_DBLCLK || n->code == NM_RETURN) {
                enter_item();
            } else if (n->code == LVN_KEYDOWN && ((NMLVKEYDOWN *) lp)->wVKey == VK_BACK) {
                go_back();
            }
        }
        return 0;
    }
    case WM_APP_LOADED:
        loaded((Result *) lp);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR cmdline, int show)
{
    WNDCLASSW wc;
    INITCOMMONCONTROLSEX icc;
    MSG msg;
    HWND hwnd;
    LPWSTR *argv;
    int argc = 0;

    (void) previous;
    (void) cmdline;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);
    if (!exp_net_open()) {
        WCHAR *w = wide(exp_net_error());
        MessageBoxW(NULL, w != NULL ? w : L"", L"ExpReader", MB_ICONERROR);
        free(w);
        return 1;
    }
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hbrBackground = (HBRUSH) (COLOR_BTNFACE + 1);
    wc.lpszClassName = L"ExpReader";
    RegisterClassW(&wc);
    hwnd = CreateWindowExW(0, L"ExpReader", L"ExpReader " WIDEN(EXP_CLIENT_VERSION) L" - Exponential",
                           WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 900, 600, NULL, NULL, instance, NULL);
    if (hwnd == NULL) {
        return 1;
    }
    argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv != NULL && argc > 1) {
        SetWindowTextW(g_url, argv[1]);
        if (argc > 2) {
            SetWindowTextW(g_location, argv[2]);
        }
    }
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);
    if (argv != NULL && argc > 1) {
        open_site();
    } else {
        SetFocus(g_url);
        SendMessageW(g_url, EM_SETSEL, 8, 8);
    }
    if (argv != NULL) {
        LocalFree(argv);
    }
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    exp_free(g_page);
    exp_client_free(g_client);
    exp_net_close();
    return (int) msg.wParam;
}
