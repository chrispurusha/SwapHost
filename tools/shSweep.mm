/*
 * SwapHost - whether one plug-in sounds after a switch as it does freshly loaded.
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

// shSweep <plug-in.vst3> <folder of states, <class id>-0 and -1>: one line. Docs/code-notes/shHost.md §4

#include "../src/shHost.cpp"

namespace Steinberg
{

DEF_CLASS_IID(IPlugFrame)

}

#include <atomic>
#include <cmath>
#include <objc/runtime.h>
#include <mach/mach.h>
#include <pthread.h>
#include <unistd.h>

#define RATE     (48000.0)
#define BLOCK    (512)
#define PARTS    (10)     // a tenth of a second each

static tShHost *         gHost;
static std::atomic<bool> gStop{false}, gPlay{false};
static double            gSum[PARTS];

static double seconds(void) {
    return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 1e-9;
}

static void * audio(void *) {
    static float in[BLOCK], left[BLOCK], right[BLOCK];
    double                  next = seconds();
    int64_t                 at = 0, from = -1;
    bool                    held = false;

    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);

    while (!gStop) {
        tShTime  time  = {};
        tShEvent events[3];
        uint32_t count = 0;

        time.playing    = true;
        time.tempo      = 120.0;
        time.timeSigNum = time.timeSigDen = 4;
        time.beat       = (double)at / RATE * 2.0;
        time.barStart   = floor(time.beat / 4.0) * 4.0;
        time.sample     = time.continuous = at;

        if (gPlay != held) {
            held = gPlay;
            from = held ? at : -1;

            for (uint8_t key : {(uint8_t)36, (uint8_t)48, (uint8_t)60}) {
                events[count++] = (tShEvent){
                    held ? eShNoteOn : eShNoteOff, 0u, 0u, key, held ? 0.787f : 0.0f
                };
            }
        }

        for (int i = 0; i < BLOCK; i++) {    // an effect's sound: the same noise each time
            uint32_t n = (uint32_t)((from >= 0) ? (at - from + i) : 0) * 2654435761u;

            n    ^= n >> 15;
            in[i] = held ? 0.2f * ((float)(n & 0xFFFFu) / 32768.0f - 1.0f) : 0.0f;
        }

        sh_host_process(gHost, &time, events, count, in, in, left, right, BLOCK);

        for (int i = 0; held && (i < BLOCK); i++) {
            int64_t part = (at - from + i) / (int64_t)(RATE / 10.0);

            if (part < PARTS) {
                gSum[part] += left[i] * left[i] + right[i] * right[i];
            }
        }

        at   += BLOCK;
        next += BLOCK / RATE;
        double wait = next - seconds();

        if (wait > 0.0) {
            usleep((useconds_t)(wait * 1e6));
        } else {
            next = seconds();
        }
    }
    return nullptr;
}

static double megabytes(void) {
    task_vm_info_data_t    info;
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;

    task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &n);
    return (double)info.phys_footprint / 1048576.0;
}

static void pump(double time) {
    double end = seconds() + time;

    while (seconds() < end) {
        [[NSRunLoop mainRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.002]];
        sh_host_tick(gHost);
    }
}

static void play(double * out) {
    memset(gSum, 0, sizeof(gSum));
    gPlay = true;
    pump(1.05);
    memcpy(out, gSum, sizeof(gSum));
    gPlay = false;
    pump(0.9);
}

static double level(const double * sum, int from, int to) {
    double all = 0.0;

    for (int i = from; i < to; i++) {
        all += sum[i];
    }

    return 10.0 * log10(all / ((to - from) * RATE / 10.0) + 1e-12);
}

static std::vector<uint8_t> state_file(const std::string &path) {
    NSData * data = [NSData dataWithContentsOfFile:@(path.c_str())];

    return data ? std::vector<uint8_t>((const uint8_t *)data.bytes, (const uint8_t *)data.bytes + data.length) : std::vector<uint8_t>();
}

// A message box nobody can answer here: its words printed, and answered with its first button
static NSModalResponse answer(NSAlert * box, SEL) {
    printf("asks: %s / %s\n", box.messageText.UTF8String, box.informativeText.UTF8String);
    fflush(stdout);
    return NSAlertFirstButtonReturn;
}

int main(int argc, char ** argv) {
    char                 why[128] = "", cid[40];
    size_t               len                      = 0;
    pthread_t            thread;
    double               fresh[PARTS], again[PARTS], other[PARTS], after[PARTS], later[PARTS], quick[PARTS], start = seconds();
    const char *         name                     = strrchr(argv[1], '/') + 1;
    TUID                 id                       = {};

    [NSApplication sharedApplication];
    method_setImplementation(class_getInstanceMethod([NSAlert class], @selector(runModal)), (IMP)answer);
    [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    IPluginFactory *     factory                  = (argc > 2) ? take_bundle(argv[1]) : nullptr;
    tShHost              kind;

    if ((factory == nullptr) || !choose_class(factory, false, id, &kind)) {
        printf("%s | not loaded\n", name);
        _exit(1);
    }
    let_go_of_bundle(argv[1]);

    for (int i = 0; i < 16; i++) {
        snprintf(cid + 2 * i, 3, "%02X", (uint8_t)id[i]);
    }

    gHost = sh_host_create(argv[1], false, why, sizeof(why));

    if ((gHost == nullptr) || !sh_host_start(gHost, RATE, BLOCK, false)) {
        printf("%s | not started: %s\n", name, why);
        _exit(1);
    }
    double               loaded                   = seconds() - start;

    pthread_create(&thread, nullptr, audio, nullptr);
    pump(1.0);
    uint8_t *            own                      = sh_host_get_state(gHost, &len);
    std::vector<uint8_t> plain(own, own + len), a = state_file(std::string(argv[2]) + "/" + cid + "-0"), b = state_file(std::string(argv[2]) + "/" + cid + "-1");
    int                  states                   = (a.empty() ? 0 : 1) + (b.empty() ? 0 : 1);

    a     = a.empty() ? plain : a;
    b     = b.empty() ? plain : b;
    sh_host_set_state(gHost, a.data(), a.size());
    pump(3.0);
    play(fresh);

    if ((argc > 3) && (strcmp(argv[3], "keeps") == 0)) {       // what it holds on to at every change: notes §7
        double at[4];

        for (int n = 0; n < 80; n++) @autoreleasepool {
            if ((n % 20) == 0) {
                at[n / 20] = megabytes();
            }
            sh_host_set_state(gHost, (n & 1) ? a.data() : b.data(), (n & 1) ? a.size() : b.size());
            gPlay = true;
            pump(0.08);
            gPlay = false;
            pump(0.04);
        }

        printf("%s | keeps %.2f %.2f MB a change, %.0f MB\n", name, (at[2] - at[1]) / 20.0, (at[3] - at[2]) / 20.0, at[3]);
        fflush(stdout);
        _exit(0);
    }

    if (argc > 3) {                                          // the last one gone, and another made: notes §5
        gStop = true;
        pthread_join(thread, nullptr);
        sh_host_destroy(gHost);
        gHost = sh_host_create(argv[1], false, why, sizeof(why));

        if ((gHost == nullptr) || !sh_host_start(gHost, RATE, BLOCK, false)) {
            printf("%s | not made again: %s\n", name, why);
            _exit(1);
        }
        gStop = false;
        pthread_create(&thread, nullptr, audio, nullptr);
        pump(1.0);
        sh_host_set_state(gHost, a.data(), a.size());
        pump(3.0);
        play(again);
        gStop = true;
        pthread_join(thread, nullptr);
        sh_host_destroy(gHost);
        printf("%s | first %.1f anew %.1f\n", name, level(fresh, 0, PARTS), level(again, 0, PARTS));
        fflush(stdout);
        exit(0);                                             // not _exit(): the plug-in's own farewell is part of it
    }
    play(again);                                             // what it varies by itself
    sh_host_set_state(gHost, b.data(), b.size());
    pump(1.0);
    play(other);
    double from = seconds();
    bool   took = sh_host_set_state(gHost, a.data(), a.size());
    double set  = seconds() - from;

    pump(getenv("SETTLE") ? atof(getenv("SETTLE")) : 0.15);
    play(after);
    pump(1.5);
    play(later);
    sh_host_set_state(gHost, b.data(), b.size());
    pump(0.6);
    sh_host_set_state(gHost, a.data(), a.size());
    pump(0.01);
    play(quick);
    gStop = true;
    pthread_join(thread, nullptr);
    printf("%s | %s | states %d | load %.1f s | set %.0f ms%s | fresh %.1f again %.1f other %.1f after %.1f later %.1f quick %.1f | start: %.1f %.1f %.1f %.1f\n", name, sh_host_name(gHost), states, loaded,
           set * 1e3, took ? "" : " refused", level(fresh, 0, PARTS), level(again, 0, PARTS), level(other, 0, PARTS), level(after, 0, PARTS), level(later, 0, PARTS), level(quick, 0, PARTS),
           level(fresh, 0, 2), level(again, 0, 2), level(after, 0, 2), level(quick, 0, 2));
    fflush(stdout);
    _exit(0);
}
