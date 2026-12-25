/*
 * SwapHost - the built VST3 as a host runs it, with a real plug-in inside: program changes, and what each sounds like.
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

// shHostTest <SwapHost.vst3> <plug-in.vst3> <out folder> <component state>...
// The states become programs 1, 2, 3...; each is played by a program change and its notes written to a WAV-less .f32

#if defined (__APPLE__)
#import <Cocoa/Cocoa.h>
extern "C" void * objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void * pool);

struct Pool {
    void * pool = objc_autoreleasePoolPush();

    ~Pool() {objc_autoreleasePoolPop(pool);}
};
#else
struct Pool {
    ~Pool() {
    }
};
#if defined (_WIN32)
#include <windows.h>
#include <mmsystem.h>
#include <ole2.h>
#endif
#endif

#include "../src/shHost.cpp"
#include "../src/shTable.h"

namespace Steinberg
{

#if defined (__APPLE__)
DEF_CLASS_IID(IPlugFrame)     // the plug-in has it from SynthLib
DEF_CLASS_IID(IPlugViewContentScaleSupport)
#endif

}

#include <cmath>
#include <pthread.h>
#include <unistd.h>

#define RATE       (48000.0)
#define BLOCK      (512u)
#define PROGRAM    (9u)    // shPlugin.h's kProgram

static tShHost *           gOuter;
static std::atomic<bool>   gStop{false}, gHold{false}, gArmed{false};
static std::atomic<int>    gProgram{-1};
static std::atomic<double> gWorst{0.0};
static std::vector<float>  gHeard;

static double seconds(void) {
    return sh_now();
}

static double megabytes(void) {
    return sh_megabytes();
}

static void * play(void *) {
    static const uint8_t keys[4] = {38, 50, 62, 74};
    float                left[BLOCK], right[BLOCK];
    bool                 held    = false;
    int64_t              at      = 0;
    double               next    = seconds();

#if defined (__APPLE__)
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#elif defined (_WIN32)
    timeBeginPeriod(1);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
#endif

    while (!gStop) {
        tShEvent events[4];
        uint32_t count   = 0;
        int      program = gProgram.exchange(-1);

        if (gArmed.exchange(false)) {        // a clip starting: the bar line, the program change and the notes in one block
            at = 0;
            gHeard.clear();
        }

        if (program >= 0) {
            gOuter->handler.moved.put(PROGRAM, program / 127.0, false);
        }

        if (gHold != held) {
            held = gHold;

            for (uint8_t key : keys) {
                events[count++] = (tShEvent){
                    held ? eShNoteOn : eShNoteOff, 0u, 0u, key, held ? 0.787f : 0.0f
                };
            }
        }
        tShTime  time    = {};

        time.playing    = true;
        time.tempo      = 120.0;
        time.timeSigNum = time.timeSigDen = 4;
        time.sample     = time.continuous = at;
        time.beat       = (double)at / RATE * 2.0;
        time.barStart   = floor(time.beat / 4.0) * 4.0;
        double   start   = seconds();

        sh_host_process(gOuter, &time, events, count, nullptr, nullptr, left, right, BLOCK);
        double   took    = seconds() - start;

        if (took > gWorst) {
            gWorst = took;
        }

        if (gHeard.size() < (size_t)(RATE * 4.0)) {
            gHeard.insert(gHeard.end(), left, left + BLOCK);
        }
        at             += BLOCK;
        next           += (double)BLOCK / RATE;
        double   wait    = next - seconds();

        if (wait > 0.0) {
            usleep((useconds_t)(wait * 1e6));
        } else {
            next = seconds();
        }
    }
    return nullptr;
}

static void pump(double time) {
    double end = seconds() + time;

    while (seconds() < end) {
#if defined (__APPLE__)
        [[NSRunLoop mainRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow: 0.002]];
#elif defined (_WIN32)
        MSG message;

        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 2, QS_ALLINPUT);
#else
        usleep(2000);    // the main thread is shPlatformLinux.c's own
#endif
    }
}

static std::string read_file(const char * path) {
    std::string all;
    FILE *      f = fopen(path, "rb");
    char        part[65536];
    size_t      n;

    while ((f != nullptr) && ((n = fread(part, 1, sizeof(part), f)) > 0)) {
        all.append(part, n);
    }

    if (f != nullptr) {
        fclose(f);
    }
    return all;
}

#if defined (_WIN32)
// CLICKS="c 550 72;w 3;p shot.bmp;t C:\path;...": clicks in the panel, waits, pictures of the screen, typing. Docs/code-notes/shPlatform.md §5
static HWND gPanel;

static void picture(const char * path) {
    int              w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    HDC              screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    BITMAPINFO       info   = {{sizeof(BITMAPINFOHEADER), w, h, 1, 32, BI_RGB, 0, 0, 0, 0, 0}, {}};
    void *           bits   = nullptr;
    HBITMAP          bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    DWORD            size   = (DWORD)(w * h * 4);
    BITMAPFILEHEADER head   = {0x4d42, 54u + size, 0, 0, 54u};

    SelectObject(dc, bitmap);
    BitBlt(dc, 0, 0, w, h, screen, 0, 0, SRCCOPY);
    FILE *           f      = fopen(path, "wb");

    if (f != nullptr) {
        fwrite(&head, 1, sizeof(head), f);
        fwrite(&info.bmiHeader, 1, 40, f);
        fwrite(bits, 1, size, f);
        fclose(f);
    }
    DeleteDC(dc);
    DeleteObject(bitmap);
    ReleaseDC(nullptr, screen);
}

static void key(WORD code, WORD unicode) {
    INPUT in[2] = {};

    in[0].type       = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wVk     = in[1].ki.wVk = code;
    in[0].ki.wScan   = in[1].ki.wScan = unicode;
    in[0].ki.dwFlags = (unicode != 0) ? KEYEVENTF_UNICODE : 0;
    in[1].ki.dwFlags = in[0].ki.dwFlags | KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}

static void * drive(void *) {
    std::string all = getenv("CLICKS");

    for (size_t at = 0; at < all.size();) {
        size_t      end  = std::min(all.find(';', at), all.size());
        std::string step = all.substr(at, end - at);
        int         x = 0, y = 0;

        at = end + 1;

        if (sscanf(step.c_str(), "c %d %d", &x, &y) == 2) {
            RECT   r;
            HWND   to    = GetWindow(gPanel, GW_CHILD);

            GetClientRect(to, &r);
            LPARAM where = MAKELPARAM(x * r.right / 800, y * r.right / 800);

            PostMessageW(to, WM_MOUSEMOVE, 0, where);
            PostMessageW(to, WM_LBUTTONDOWN, MK_LBUTTON, where);
            Sleep(120);
            PostMessageW(to, WM_LBUTTONUP, 0, where);
        } else if (step[0] == 'w') {
            Sleep((DWORD)(atof(step.c_str() + 1) * 1000.0));
        } else if (step[0] == 'p') {
            picture(step.c_str() + 2);
        } else if (step[0] == 't') {
            for (size_t i = 2; i < step.size(); i++) {
                key(0, (WORD)step[i]);
            }

            key(VK_RETURN, 0);
        } else if (step[0] == 'x') {    // the front window's close button
            PostMessageW(GetForegroundWindow(), WM_CLOSE, 0, 0);
        }
    }

    gStop = true;
    return nullptr;
}
#endif

// A plug-in that has moved, and one that is not there: Docs/code-notes/shHost.md §8
static int missing(const char * swapHost, const std::string &name, const std::string &state) {
    int failed = 0;

    for (int test = 0; test < 3; test++) {
        const char *       title[3] = {"moved: found in the plug-in folders and its sound put in", "missing: silent, and what the project held is given back as it was",
                                       "missing effect: the sound goes by"};
        tShTable *         table    = (tShTable *)calloc(1, sizeof(tShTable));
        char               why[128] = "";
        size_t             len = 0, size = 0;
        uint32_t           n        = (uint32_t)state.size();
        std::string        all((const char *)&n, 4);

        all += state;
        snprintf(table->path, sizeof(table->path), "/Nowhere/%s", (test == 0) ? name.c_str() : "Not A Plug-in.vst3");

        for (int i = 0; i < 2; i++) {
            sh_blob_copy(&table->program[i].state, all.data(), all.size());
        }

        uint8_t *          blob     = sh_table_write(table, &len);
        std::string        outer((const char *)&len, 4);

        outer.append((const char *)blob, len);
        tShHost *          h        = sh_host_create(swapHost, test == 2, why, sizeof(why));
        std::vector<float> in(BLOCK, 0.25f), left(BLOCK), right(BLOCK);
        double             heard    = 0.0;

        sh_host_start(h, RATE, BLOCK, false);
        sh_host_set_state(h, (const uint8_t *)outer.data(), outer.size());

        for (int b = 0; b < 300; b++) {
            Pool     pool;
            tShTime  time = {};
            tShEvent note = {eShNoteOn, 0u, 0u, 48u, 0.8f};

            time.tempo      = 120.0;
            time.timeSigNum = time.timeSigDen = 4;
            time.sample     = time.continuous = (int64_t)b * BLOCK;
            sh_host_process(h, &time, &note, (b == 100) ? 1u : 0u, in.data(), in.data(), left.data(), right.data(), BLOCK);
            heard           = (b >= 100) ? fmax(heard, fabs(left[BLOCK / 2])) : 0.0;
            pump(0.004);
        }

        uint8_t *          back     = sh_host_get_state(h, &size);

        bool               kept     = std::string((const char *)back, size).find(std::string((const char *)blob, len)) != std::string::npos;
        bool               ok       = (test == 0) ? (heard > 0.001) : ((test == 1) ? ((heard == 0.0) && kept) : ((fabs(heard - 0.25) < 0.001) && kept));

        printf("%s %s (%.3f)\n", ok ? "ok     " : "FAILED ", title[test], heard);
        failed += ok ? 0 : 1;
        sh_host_destroy(h);
        sh_table_clear(table);
        free(table);
        free(blob);
        free(back);
    }

    return failed;
}

// Edits the plug-in has announced and not been given yet must not land on the sound put in after them - shHost notes §9
static int leftover(const char * path, const std::string &state) {
    char      error[256] = "";
    tShHost * h          = sh_host_create(path, false, error, sizeof(error));
    size_t    before = 0, after = 0;
    auto      run = [h](int blocks) {
        std::vector<float> left(BLOCK), right(BLOCK);

        for (int b = 0; b < blocks; b++) {
            Pool    pool;
            tShTime time = {};

            time.tempo      = 120.0;
            time.timeSigNum = time.timeSigDen = 4;
            time.sample     = time.continuous = (int64_t)b * BLOCK;
            sh_host_process(h, &time, nullptr, 0u, left.data(), right.data(), left.data(), right.data(), BLOCK);
            pump(0.004);
        }
    };

    if (h == nullptr) {
        printf("FAILED  %s\n", error);
        return 1;
    }
    sh_host_start(h, RATE, BLOCK, false);
    run(100);
    uint32_t    n   = (uint32_t)state.size();
    std::string all((const char *)&n, 4);

    all += state;
    sh_host_set_state(h, (const uint8_t *)all.data(), all.size());
    run(100);
    uint8_t *   was = sh_host_get_state(h, &before);

    for (int32 i = 0; (h->controller != nullptr) && (i < h->controller->getParameterCount()) && (i < 200); i++) {
        ParameterInfo info = {};

        if ((h->controller->getParameterInfo(i, info) == kResultOk) && (info.flags & ParameterInfo::kCanAutomate)) {
            h->handler.performEdit(info.id, (h->controller->getParamNormalized(info.id) < 0.5) ? 0.9 : 0.1);
        }
    }

    sh_host_set_state(h, was, before);
    run(100);
    uint8_t *   is  = sh_host_get_state(h, &after);
    bool        ok  = (before == after) && (memcmp(was, is, before) == 0);

    printf("%s leftover edits do not reach the next sound\n", ok ? "ok     " : "FAILED ");
    return ok ? 0 : 1;
}

// An export: a program change on every second, rendered as fast as it goes. Held, the main thread waits for each block and runs its
// messages only now and then, as Cubase's does - shEngine notes §9
#define EXPORT_SECONDS    (8)

static std::atomic<int> gWanted{0}, gMade{0};

static void * render(void *) {
    float left[BLOCK], right[BLOCK];

    for (int b = 0; !gStop; b++) {
        while ((gWanted <= b) && !gStop) {
            usleep(50);
        }
        tShTime  time = {};
        tShEvent note = {eShNoteOn, 0u, 0u, 50, 0.787f};
        int64_t  at   = (int64_t)b * BLOCK;
        int      was = (int)((at - BLOCK) / (int64_t)RATE), is = (int)(at / (int64_t)RATE);

        time.playing    = true;
        time.tempo      = 120.0;
        time.timeSigNum = time.timeSigDen = 4;
        time.sample     = time.continuous = at;
        time.beat       = (double)at / RATE * 2.0;
        time.barStart   = floor(time.beat / 4.0) * 4.0;

        if ((b > 0) && (is != was)) {
            gOuter->handler.moved.put(PROGRAM, (is % 2) / 127.0, false);
        }
        sh_host_process(gOuter, &time, &note, (b == 0) ? 1u : 0u, nullptr, nullptr, left, right, BLOCK);
        gHeard.insert(gHeard.end(), left, left + BLOCK);
        gMade           = b + 1;
    }

    return nullptr;
}

static int export_song(bool held) {
    int       blocks  = (int)((EXPORT_SECONDS * RATE) / BLOCK);
    double    start = seconds(), pumped = start;
    pthread_t thread;
    double    longest = 0.0;

    gHeard.clear();
    gStop = false;
    gMade = gWanted = 0;
    pthread_create(&thread, nullptr, render, nullptr);

    for (int b = 0; b < blocks; b++) {
        gWanted = b + 1;

        while (gMade <= b) {
            if (held) {
                usleep(50);
            } else {
                pump(0.0005);
            }
        }

        if ((seconds() - pumped) > 0.1) {
            pump(0.01);
            pumped = seconds();
        }
    }

    gStop = true;
    pthread_join(thread, nullptr);
    double took = seconds() - start;

    for (int s = 1; s < EXPORT_SECONDS; s++) {      // after each change, how long until it sounds again
        size_t at = (size_t)(s * RATE) + (size_t)(0.03 * RATE), from = at;

        while ((at < gHeard.size()) && (fabsf(gHeard[at]) < 1e-4f)) {
            at++;
        }
        longest = fmax(longest, 0.03 + ((double)(at - from) / RATE));
    }

    bool   ok   = (took < (EXPORT_SECONDS * 1.5)) && (longest < 0.15);

    printf("%s export, main thread %s: %d s of song in %.1f s, at most %.0f ms from a change to its sound\n", ok ? "ok     " : "FAILED ",
           held ? "held" : "free", EXPORT_SECONDS, took, longest * 1000.0);
    return ok ? 0 : 1;
}

static void open_outer(void * title, int) {
    printf("window: %s\n", sh_host_open_window(gOuter, (const char *)title, [](void *) {
    }, nullptr) ? "open" : "NOT OPENED");
}

static void close_outer(void *, int) {
    sh_host_close_window(gOuter);
}

int main(int argc, char ** argv) {
    char       why[128] = "";
    int        states   = argc - 4;
    tShTable * table    = (tShTable *)calloc(1, sizeof(tShTable));
    pthread_t  thread;
    size_t     len      = 0;

    setvbuf(stdout, nullptr, _IONBF, 0);
#if defined (__APPLE__)
    [NSApplication sharedApplication];
#elif defined (_WIN32)
    OleInitialize(nullptr);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
#endif

    if (states < 1) {
        fprintf(stderr, "usage: shHostTest <SwapHost.vst3> <plug-in.vst3> <out folder> <component state>...\n");
        return 2;
    }

    if (getenv("LEFTOVER") != nullptr) {
        int failed = leftover(argv[2], read_file(argv[4]));

        fflush(stdout);
        _exit(failed);
    }

    if (getenv("MISSING") != nullptr) {
        int failed = missing(argv[1], std::string(strrchr(argv[2], '/') + 1), read_file(argv[4]));

        fflush(stdout);
        _exit((failed == 0) ? 0 : 1);
    }
    snprintf(table->path, sizeof(table->path), "%s", argv[2]);

    for (int i = 0; i < states; i++) {
        std::string state = read_file(argv[4 + i]);
        uint32_t    n     = (uint32_t)state.size();
        std::string all((const char *)&n, 4);

        all += state;
        sh_blob_copy(&table->program[i].state, all.data(), all.size());
        snprintf(table->program[i].name, SH_NAME_MAX, "State %d", i + 1);
    }

    uint8_t *   blob  = sh_table_write(table, &len);
    std::string outer;
    uint32_t    n     = (uint32_t)len;

    outer.assign((const char *)&n, 4);
    outer.append((const char *)blob, len);
    gOuter = sh_host_create(argv[1], false, why, sizeof(why));

    if ((gOuter == nullptr) || !sh_host_start(gOuter, RATE, BLOCK, false)) {
        fprintf(stderr, "%s\n", why);
        return 1;
    }
    printf("before: %.0f MB\n", megabytes());
    double      start = seconds();

    sh_host_set_state(gOuter, (const uint8_t *)outer.data(), outer.size());
    printf("restored, plug-in loaded: %.2f s\n", seconds() - start);

    if (getenv("EXPORT") != nullptr) {
        sh_host_start(gOuter, RATE, BLOCK, true);
        pump(1.0);
        int failed = export_song(false) + export_song(true);

        fflush(stdout);
        _exit((failed == 0) ? 0 : 1);
    }
    pthread_create(&thread, nullptr, play, nullptr);
    pump(4.0);

#if defined (__linux__)
    if (getenv("WINDOW") != nullptr) {    // for that many seconds, to be looked at and clicked from outside
        sh_at_once(open_outer, (void *)"SwapHost test", 0);
        pump(atof(getenv("WINDOW")));
        gStop = true;
        pthread_join(thread, nullptr);
        sh_at_once(close_outer, nullptr, 0);
        sh_host_destroy(gOuter);
        pump(0.5);
        printf("taken down with its windows\n");
        _exit(0);
    }
#endif

#if defined (_WIN32)
    if (getenv("CLICKS") != nullptr) {
        pthread_t hand;

        sh_host_open_window(gOuter, "SwapHost test", [](void *) {
        }, nullptr);
        gPanel = (HWND)sh_window_parent(gOuter->frame.window);
        pthread_create(&hand, nullptr, drive, nullptr);

        while (!gStop) {
            pump(0.05);
        }
        pthread_join(hand, nullptr);
        pthread_join(thread, nullptr);
        sh_host_destroy(gOuter);
        pump(0.5);
        printf("taken down with its windows\n");
        fflush(stdout);
        _exit(0);
    }
#endif

    if (getenv("SOAK") != nullptr) {    // programs changed at any moment, notes and the window with them; then the rate
        double   end   = seconds() + atof(getenv("SOAK"));
        int      made  = 0;
        uint32_t dice  = 12345u;
        double   first = 0.0;

        gWorst = 0.0;

        while (seconds() < end) {
            Pool pool;

            dice     = dice * 1664525u + 1013904223u;
            gProgram = (int)((dice >> 8) % (uint32_t)states);
            gHold    = (dice >> 20) & 1u;
            pump(0.02 + (getenv("SOAK_FAST") ? 0.08 : 0.68) * (double)((dice >> 12) & 255u) / 255.0);
            made++;

            if (made == 20) {
                first = megabytes();
            }

            if (((made % 15) == 0) && (getenv("SOAK_CLOSED") == nullptr)) {
                sh_at_once(open_outer, (void *)"soak", 0);
            } else if ((made % 15) == 7) {
                sh_at_once(close_outer, nullptr, 0);
            }
        }
        sh_at_once(close_outer, nullptr, 0);
        gHold = false;
        printf("soak: %d changes, %.0f MB after 20, %.0f MB now, worst block %.1f ms\n", made, first, megabytes(), gWorst * 1000.0);
        gStop = true;
        pthread_join(thread, nullptr);

        for (double rate : {44100.0, 96000.0, RATE}) {
            sh_host_stop(gOuter);
            printf("restarted at %.0f: %s\n", rate, sh_host_start(gOuter, rate, BLOCK, false) ? "yes" : "NO");
            pump(1.0);
        }

        gStop = false;
        pthread_create(&thread, nullptr, play, nullptr);
        pump(3.0);
    }

    for (int round = 0; round < ((getenv("SOAK") != nullptr) ? 1 : 2); round++) {
        for (int i = 1; i <= states; i++) {
            int    to    = i % states;
            char   path[1024];

            gHold    = false;
            pump(0.5);
            gWorst   = 0.0;
            gProgram = to;
            gHold    = true;
            gArmed   = true;
            pump(4.3);
            snprintf(path, sizeof(path), "%s/program%d-%d.f32", argv[3], to + 1, round);
            FILE * f     = fopen(path, "wb");

            if (f != nullptr) {
                fwrite(gHeard.data(), 4, gHeard.size(), f);
                fclose(f);
            }
            size_t first = 0;

            while ((first < gHeard.size()) && (fabsf(gHeard[first]) < 0.001f)) {
                first++;
            }
            printf("program %d: heard after %.3f s, worst block %.1f of %.1f ms, %.0f MB\n", to + 1, first / RATE, gWorst * 1000.0,
                   BLOCK / RATE * 1000.0, megabytes());
        }
    }

    start = seconds();
    uint8_t * back  = sh_host_get_state(gOuter, &len);

    printf("saved: %.1f MB in %.0f ms\n", len / 1048576.0, (seconds() - start) * 1000.0);
    pump(0.1);
    sh_host_set_state(gOuter, back, len);
    pump(0.5);
    uint8_t * again = nullptr;
    size_t    size  = 0;

    again = sh_host_get_state(gOuter, &size);
    printf("restored and saved again: %s\n", ((size == len) && (memcmp(back, again, len) == 0)) ? "the same" : "DIFFERENT");
    gStop = true;
    pthread_join(thread, nullptr);
    sh_host_destroy(gOuter);
    pump(0.3);
    double    left  = megabytes();

    pump(6.0);    // some free what they hold on a thread of their own
    printf("taken down cleanly, %.0f MB, %.0f MB six seconds later\n", left, megabytes());
    fflush(stdout);
    _exit(0);
}
