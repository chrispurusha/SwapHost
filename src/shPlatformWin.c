/*
 * SwapHost - what Windows does its own way.
 *
 * Copyright (C) 2026 Chris Turner <chris_purusha@icloud.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
// Notes: Docs/code-notes/shPlatform.md - "// notes §k" refers there.

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <psapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shPlatform.h"

#define TICK_MS         (5)
#define PATH_CHARS      (1024)
#define PATH_MAX_       (1024)
#define WM_TICK         (WM_APP + 1)
#define WM_LATER        (WM_APP + 2)

#if defined (__aarch64__)
#define IMAGE_FOLDER    L"arm64-win"
#else
#define IMAGE_FOLDER    L"x86_64-win"
#endif

static HINSTANCE own_module(void) {
    static HINSTANCE module = NULL;

    if (module == NULL) {    // pinned: the messages to come would outlive it. notes §2
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)(void *)own_module, &module);
    }
    return module;
}

static void to_wide(const char * path, wchar_t * out, size_t len) {    // with Windows' own separators
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, out, (int)len) == 0) {
        out[0] = L'\0';
    }

    for ( ; *out != L'\0'; out++) {
        if (*out == L'/') {
            *out = L'\\';
        }
    }
}

static void to_path(const wchar_t * wide, char * out, size_t len) {
    if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, (int)len, NULL, NULL) == 0) {
        out[0] = '\0';
    }

    for ( ; *out != '\0'; out++) {
        if (*out == '\\') {
            *out = '/';
        }
    }
}

// ---- Time, memory, the main thread ------------------------------------------------------------------------------

typedef struct {
    void (*work)(void * user, int number);
    void * user;
    int    number;
} tLater;

struct tShTicker {
    void        (*tick)(void * user);
    void *      user;
    unsigned    round;
    tShTicker * next;
};

static INIT_ONCE        gOnce = INIT_ONCE_STATIC_INIT;
static CRITICAL_SECTION gTickLock;           // held through a tick, so that a stop from another thread waits for it
static tShTicker *      gTicker;
static unsigned         gRound;
static MMRESULT         gTimer;
static volatile LONG    gPosted;
static HWND             gMessages;
static DWORD            gMainThread;

double sh_now(void) {
    static LARGE_INTEGER rate;
    LARGE_INTEGER        now;

    if (rate.QuadPart == 0) {
        QueryPerformanceFrequency(&rate);
    }
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart / (double)rate.QuadPart;
}

void sh_sleep(double seconds) {
    Sleep((DWORD)((seconds * 1000.0) + 0.5));
}

double sh_megabytes(void) {
    PROCESS_MEMORY_COUNTERS_EX info = {.cb = sizeof(info)};

    return K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&info, sizeof(info)) ? (double)info.PrivateUsage / 1048576.0 : 0.0;
}

static void tick_all(void) {
    EnterCriticalSection(&gTickLock);
    unsigned    round = ++gRound;
    tShTicker * t     = gTicker;

    while (t != NULL) {
        if (t->round >= round) {
            t = t->next;
            continue;
        }
        t->round = round;
        t->tick(t->user);
        t        = gTicker;     // from the start: a tick may have ended any of them
    }
    LeaveCriticalSection(&gTickLock);
}

static LRESULT CALLBACK messages_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_TICK) {
        InterlockedExchange(&gPosted, 0);
        tick_all();
        return 0;
    }

    if (message == WM_LATER) {
        tLater later = *(tLater *)lParam;

        free((void *)lParam);
        later.work(later.user, later.number);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

static void CALLBACK timer_fired(UINT id, UINT message, DWORD_PTR user, DWORD_PTR a, DWORD_PTR b) {
    (void)id;
    (void)message;
    (void)user;
    (void)a;
    (void)b;

    if (InterlockedExchange(&gPosted, 1) == 0) {    // never two waiting
        PostMessageW(gMessages, WM_TICK, 0, 0);
    }
}

static BOOL CALLBACK begin(PINIT_ONCE once, PVOID parameter, PVOID * context) {
    WNDCLASSW kind = {.lpfnWndProc = messages_proc, .hInstance = own_module(), .lpszClassName = L"SwapHostMessages"};

    (void)once;
    (void)parameter;
    (void)context;
    InitializeCriticalSection(&gTickLock);
    RegisterClassW(&kind);
    gMessages   = CreateWindowExW(0, kind.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, kind.hInstance, NULL);
    gMainThread = GetCurrentThreadId();
    return TRUE;
}

void sh_app_name(char * out, size_t len) {
    wchar_t   path[PATH_CHARS];
    DWORD     got  = GetModuleFileNameW(NULL, path, PATH_CHARS);
    wchar_t * name = path;

    path[(got < PATH_CHARS) ? got : (PATH_CHARS - 1)] = 0;

    for (wchar_t * c = path; *c != 0; c++) {
        name = ((*c == L'\\') || (*c == L'/')) ? (c + 1) : name;
    }

    if (WideCharToMultiByte(CP_UTF8, 0, name, -1, out, (int)len, NULL, NULL) == 0) {
        out[0] = '\0';
    }
    char *    dot  = strrchr(out, '.');

    if (dot != NULL) {
        *dot = '\0';
    }
}

bool sh_on_main_thread(void) {
    InitOnceExecuteOnce(&gOnce, begin, NULL, NULL);
    return GetCurrentThreadId() == gMainThread;
}

void sh_later(void ( *work )(void * user, int number), void * user, int number) {
    tLater * later = (tLater *)malloc(sizeof(tLater));

    InitOnceExecuteOnce(&gOnce, begin, NULL, NULL);

    if (later == NULL) {
        return;
    }
    *later = (tLater){
        work, user, number
    };

    if (!PostMessageW(gMessages, WM_LATER, 0, (LPARAM)later)) {
        free(later);
    }
}

tShTicker * sh_ticker_start(void ( *tick )(void * user), void * user) {
    tShTicker * t = (tShTicker *)calloc(1, sizeof(tShTicker));

    InitOnceExecuteOnce(&gOnce, begin, NULL, NULL);

    if (t == NULL) {
        return NULL;
    }
    EnterCriticalSection(&gTickLock);
    t->tick  = tick;
    t->user  = user;
    t->round = gRound;
    t->next  = gTicker;
    gTicker  = t;

    if (gTimer == 0) {
        gTimer = timeSetEvent(TICK_MS, 1, timer_fired, 0, TIME_PERIODIC | TIME_CALLBACK_FUNCTION);
    }
    LeaveCriticalSection(&gTickLock);
    return t;
}

void sh_ticker_stop(tShTicker * t) {
    if (t == NULL) {
        return;
    }
    EnterCriticalSection(&gTickLock);

    for (tShTicker ** at = &gTicker; *at != NULL; at = &(*at)->next) {
        if (*at == t) {
            *at = t->next;
            break;
        }
    }

    if ((gTicker == NULL) && (gTimer != 0)) {
        timeKillEvent(gTimer);
        gTimer = 0;
    }
    LeaveCriticalSection(&gTickLock);
    free(t);
}

const char * sh_font_path(void) {
    static char  path[PATH_MAX_];
    const char * windows = getenv("WINDIR");

    snprintf(path, sizeof(path), "%s\\Fonts\\arial.ttf", (windows != NULL) ? windows : "C:\\Windows");
    return path;
}

// ---- Plug-in files. notes §3 ------------------------------------------------------------------------------------

static bool is_folder(const wchar_t * path) {
    DWORD is = GetFileAttributesW(path);

    return (is != INVALID_FILE_ATTRIBUTES) && ((is & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

static bool is_vst3(const wchar_t * name) {
    size_t n = wcslen(name);

    return (n > 5) && (_wcsicmp(name + n - 5, L".vst3") == 0);
}

static bool is_bundle(const wchar_t * path) {
    wchar_t inside[PATH_MAX_];

    swprintf(inside, PATH_MAX_, L"%ls\\Contents", path);
    return is_vst3(path) && is_folder(inside);
}

bool sh_file_exists(const char * path) {
    wchar_t wide[PATH_MAX_];

    to_wide(path, wide, PATH_MAX_);
    return GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES;
}

static bool find_in(const wchar_t * folder, const wchar_t * name, wchar_t * out, int depth) {
    wchar_t          path[PATH_MAX_];
    WIN32_FIND_DATAW entry;
    bool             found = false;

    swprintf(path, PATH_MAX_, L"%ls\\*", folder);
    HANDLE           all   = FindFirstFileW(path, &entry);

    if (all == INVALID_HANDLE_VALUE) {
        return false;
    }

    do {
        if (wcscmp(entry.cFileName, L".") == 0 || (wcscmp(entry.cFileName, L"..") == 0)) {
            continue;
        }
        swprintf(path, PATH_MAX_, L"%ls\\%ls", folder, entry.cFileName);

        if (is_vst3(entry.cFileName)) {
            found = _wcsicmp(entry.cFileName, name) == 0;

            if (found) {
                swprintf(out, PATH_MAX_, L"%ls", path);
            }
        } else if (((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) && (depth > 0)) {
            found = find_in(path, name, out, depth - 1);
        }
    } while (!found && FindNextFileW(all, &entry));

    FindClose(all);
    return found;
}

static bool plugin_folder(int which, wchar_t * out) {    // the user's own, then everybody's
    const KNOWNFOLDERID * id[2] = {&FOLDERID_UserProgramFilesCommon, &FOLDERID_ProgramFilesCommon};
    PWSTR                 base  = NULL;
    bool                  ok    = SUCCEEDED(SHGetKnownFolderPath(id[which], 0, NULL, &base));

    if (ok) {
        swprintf(out, PATH_MAX_, L"%ls\\VST3", base);
    }
    CoTaskMemFree(base);
    return ok;
}

bool sh_find_plugin(const char * name, char * out, size_t len) {
    wchar_t want[PATH_MAX_], folder[PATH_MAX_], found[PATH_MAX_];

    to_wide(name, want, PATH_MAX_);

    for (int i = 0; i < 2; i++) {
        if (plugin_folder(i, folder) && find_in(folder, want, found, 4)) {
            to_path(found, out, len);
            return true;
        }
    }

    return false;
}

// The file window, told to take a bundle folder as the plug-in it is instead of going into it. notes §3
typedef struct {
    IFileDialogEvents face;
    wchar_t           bundle[PATH_MAX_];
} tWatcher;

static HRESULT STDMETHODCALLTYPE watcher_query(IFileDialogEvents * me, REFIID iid, void ** out) {
    bool ours = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &IID_IFileDialogEvents);

    *out = ours ? me : NULL;
    return ours ? S_OK : E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE watcher_count(IFileDialogEvents * me) {
    (void)me;
    return 1;
}

static HRESULT STDMETHODCALLTYPE watcher_event(IFileDialogEvents * me, IFileDialog * dialog) {
    (void)me;
    (void)dialog;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE watcher_changing(IFileDialogEvents * me, IFileDialog * dialog, IShellItem * folder) {
    tWatcher * w    = (tWatcher *)me;
    PWSTR      path = NULL;
    HRESULT    go   = S_OK;

    if (SUCCEEDED(IShellItem_GetDisplayName(folder, SIGDN_FILESYSPATH, &path)) && is_bundle(path)) {
        swprintf(w->bundle, PATH_MAX_, L"%ls", path);
        IFileDialog_Close(dialog, S_OK);
        go = S_FALSE;
    }
    CoTaskMemFree(path);
    return go;
}

static HRESULT STDMETHODCALLTYPE watcher_asked(IFileDialogEvents * me, IFileDialog * dialog, IShellItem * item, FDE_SHAREVIOLATION_RESPONSE * answer) {
    (void)me;
    (void)dialog;
    (void)item;
    (void)answer;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE watcher_replace(IFileDialogEvents * me, IFileDialog * dialog, IShellItem * item, FDE_OVERWRITE_RESPONSE * answer) {
    (void)me;
    (void)dialog;
    (void)item;
    (void)answer;
    return E_NOTIMPL;
}

static IFileDialogEventsVtbl kWatcher = {
    watcher_query, watcher_count, watcher_count, watcher_event, watcher_changing, watcher_event, watcher_event, watcher_asked, watcher_event, watcher_replace
};

static HWND host_window(void) {
    HWND active = GetActiveWindow();

    return (active != NULL) ? GetAncestor(active, GA_ROOTOWNER) : NULL;
}

void sh_choose_plugin(void ( *chosen )(void * user, const char * path), void * user) {
    static const COMDLG_FILTERSPEC kind    = {L"VST3 plug-ins", L"*.vst3"};
    tWatcher                       watcher = {.face = {.lpVtbl = &kWatcher}};
    IFileOpenDialog *              dialog  = NULL;
    IShellItem *                   item    = NULL;
    wchar_t                        folder[PATH_MAX_];
    char                           path[PATH_MAX_ * 3];
    DWORD                          cookie  = 0;
    HRESULT                        com     = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    if (SUCCEEDED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&dialog))) {
        IFileOpenDialog_SetTitle(dialog, L"Choose the VST3 plug-in to host. Another one empties the programs.");
        IFileOpenDialog_SetOkButtonLabel(dialog, L"Host");
        IFileOpenDialog_SetFileTypes(dialog, 1, &kind);
        IFileOpenDialog_Advise(dialog, &watcher.face, &cookie);

        if (plugin_folder(1, folder) && SUCCEEDED(SHCreateItemFromParsingName(folder, NULL, &IID_IShellItem, (void **)&item))) {
            IFileOpenDialog_SetFolder(dialog, item);
            IShellItem_Release(item);
            item = NULL;
        }
        HRESULT done = IFileOpenDialog_Show(dialog, host_window());

        if ((watcher.bundle[0] == L'\0') && SUCCEEDED(done) && SUCCEEDED(IFileOpenDialog_GetResult(dialog, &item))) {
            PWSTR file = NULL;

            if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &file)) && is_vst3(file)) {
                swprintf(watcher.bundle, PATH_MAX_, L"%ls", file);
            }
            CoTaskMemFree(file);
            IShellItem_Release(item);
        }
        IFileOpenDialog_Unadvise(dialog, cookie);
        IFileOpenDialog_Release(dialog);
    }

    if (SUCCEEDED(com)) {
        CoUninitialize();
    }

    if (watcher.bundle[0] != L'\0') {
        to_path(watcher.bundle, path, sizeof(path));
        chosen(user, path);
    }
}

void * sh_image_load(const char * bundle) {
    wchar_t         path[PATH_MAX_], file[PATH_MAX_ * 2];
    DWORD           mode;

    to_wide(bundle, path, PATH_MAX_);
    const wchar_t * name  = wcsrchr(path, L'\\');

    if (is_folder(path) && (name != NULL)) {
        swprintf(file, PATH_MAX_ * 2, L"%ls\\Contents\\" IMAGE_FOLDER L"%ls", path, name);
    } else {
        swprintf(file, PATH_MAX_ * 2, L"%ls", path);
    }
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &mode);    // no message box for one that lacks a part of its own
    HMODULE         image = LoadLibraryExW(file, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);

    SetThreadErrorMode(mode, NULL);
    return image;
}

void * sh_image_symbol(void * image, const char * name) {
    return (void *)GetProcAddress((HMODULE)image, name);
}

bool sh_image_enter(void * image, const char * bundle) {
    bool(__stdcall * entry)(void) = (bool(__stdcall *)(void))sh_image_symbol(image, "InitDll");

    (void)bundle;
    return (entry == NULL) || entry();
}

void sh_image_leave(void * image) {
    bool(__stdcall * leave)(void) = (bool(__stdcall *)(void))sh_image_symbol(image, "ExitDll");

    if (leave != NULL) {
        leave();
    }
}

// ---- The window. notes §4 ---------------------------------------------------------------------------------------

struct tShWindow {
    HWND          hwnd;
    bool          shut;     // closed() has been told
    tShWindowTell tell;
};

static float scale_of(HWND hwnd) {
    static UINT(WINAPI * dpi)(HWND) = NULL;     // Windows 10 1607 and later

    if (dpi == NULL) {
        dpi = (UINT(WINAPI *)(HWND))(void *) GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    }
    UINT now = (dpi != NULL) ? dpi(hwnd) : 0u;

    return (now > 0u) ? (float)now / 96.0f : 1.0f;
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    tShWindow * w = (tShWindow *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    if (w == NULL) {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    switch (message) {
        case WM_SIZE:

            if (wParam != SIZE_MINIMIZED) {
                w->tell.resized(w->tell.user, LOWORD(lParam), HIWORD(lParam));
            }
            return 0;

        case WM_CLOSE:    // it goes with sh_window_destroy(), once the view has let go of it

            if (!w->shut) {
                w->shut = true;
                w->tell.closed(w->tell.user);
            }
            return 0;

        case WM_DPICHANGED:
        {
            const RECT * to = (const RECT *)lParam;

            SetWindowPos(hwnd, NULL, to->left, to->top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            w->tell.scaled(w->tell.user, (float)HIWORD(wParam) / 96.0f);
            return 0;
        }

        case WM_SETFOCUS:
            SetFocus(GetWindow(hwnd, GW_CHILD));
            return 0;

        case WM_NCDESTROY:    // its owner has gone, and took it along
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            w->hwnd = NULL;
            break;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

tShWindow * sh_window_create(int width, int height, bool resizable, const char * title, const tShWindowTell * tell) {
    static ATOM kind  = 0;
    tShWindow * w     = (tShWindow *)calloc(1, sizeof(tShWindow));

    if (w == NULL) {
        return NULL;
    }

    if (kind == 0) {
        WNDCLASSW look = {
            .style         = CS_DBLCLKS,                          .lpfnWndProc   = window_proc, .hInstance = own_module(), .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW),
            .hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH), .lpszClassName = L"SwapHostWindow"
        };

        kind = RegisterClassW(&look);
    }
    DWORD       style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | (resizable ? WS_THICKFRAME : 0);

    w->tell = *tell;
    w->hwnd = CreateWindowExW(0, L"SwapHostWindow", L"", style, 0, 0, width, height, host_window(), NULL, own_module(), NULL);

    if (w->hwnd == NULL) {
        free(w);
        return NULL;
    }
    SetWindowLongPtrW(w->hwnd, GWLP_USERDATA, (LONG_PTR)w);
    sh_window_title(w, title);
    sh_window_fit(w, width, height);
    return w;
}

void * sh_window_parent(tShWindow * w) {
    return w->hwnd;
}

float sh_window_scale(tShWindow * w) {
    return scale_of(w->hwnd);
}

void sh_window_fit(tShWindow * w, int width, int height) {
    RECT whole, inside;

    GetWindowRect(w->hwnd, &whole);
    GetClientRect(w->hwnd, &inside);
    SetWindowPos(w->hwnd, NULL, 0, 0, width + (whole.right - whole.left) - inside.right, height + (whole.bottom - whole.top) - inside.bottom,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void sh_window_title(tShWindow * w, const char * title) {
    wchar_t wide[512];

    if (MultiByteToWideChar(CP_UTF8, 0, title, -1, wide, 512) > 0) {
        SetWindowTextW(w->hwnd, wide);
    }
}

void sh_window_show(tShWindow * w, bool first) {
    if (first) {
        MONITORINFO on = {.cbSize = sizeof(on)};
        RECT        now;
        HWND        by = GetWindow(w->hwnd, GW_OWNER);

        GetWindowRect(w->hwnd, &now);
        GetMonitorInfoW(MonitorFromWindow((by != NULL) ? by : w->hwnd, MONITOR_DEFAULTTOPRIMARY), &on);
        LONG        x  = (on.rcWork.left + on.rcWork.right - (now.right - now.left)) / 2;
        LONG        y  = (on.rcWork.top + on.rcWork.bottom - (now.bottom - now.top)) / 2;

        SetWindowPos(w->hwnd, NULL, (x > on.rcWork.left) ? x : on.rcWork.left, (y > on.rcWork.top) ? y : on.rcWork.top, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    ShowWindow(w->hwnd, SW_SHOW);
    SetForegroundWindow(w->hwnd);
}

void sh_window_hide(tShWindow * w) {
    HWND by = (w->hwnd != NULL) ? GetWindow(w->hwnd, GW_OWNER) : NULL;

    w->shut = true;

    if (by != NULL) {
        SetActiveWindow(by);    // or Windows may bring another program forward
    }

    if (w->hwnd != NULL) {
        ShowWindow(w->hwnd, SW_HIDE);
    }
}

void sh_window_destroy(tShWindow * w) {
    if (w->hwnd != NULL) {
        SetWindowLongPtrW(w->hwnd, GWLP_USERDATA, 0);
        DestroyWindow(w->hwnd);
    }
    free(w);
}
