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

#include "../src/shHost.mm"
#include "../src/shTable.h"

namespace Steinberg
{

DEF_CLASS_IID(IPlugFrame)     // the plug-in has it from SynthLib

}

#include <mach/mach.h>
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
    return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 1e-9;
}

static double megabytes(void) {
    task_vm_info_data_t    info;
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;

    task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &n);
    return (double)info.phys_footprint / 1048576.0;
}

static void * play(void *) {
    static const uint8_t keys[4] = {38, 50, 62, 74};
    float                left[BLOCK], right[BLOCK];
    bool                 held    = false;
    int64_t              at      = 0;
    double               next    = seconds();

    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);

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
        [[NSRunLoop mainRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.002]];
    }
}

static std::string read_file(const char * path) {
    NSData * data = [NSData dataWithContentsOfFile:@(path)];

    return std::string((const char *)data.bytes, data.length);
}

int main(int argc, char ** argv) {
    char       why[128] = "";
    int        states   = argc - 4;
    tShTable * table    = (tShTable *)calloc(1, sizeof(tShTable));
    pthread_t  thread;
    size_t     len      = 0;

    setvbuf(stdout, nullptr, _IONBF, 0);
    [NSApplication sharedApplication];

    if (states < 1) {
        fprintf(stderr, "usage: shHostTest <SwapHost.vst3> <plug-in.vst3> <out folder> <component state>...\n");
        return 2;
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
    pthread_create(&thread, nullptr, play, nullptr);
    pump(4.0);

    for (int round = 0; round < 2; round++) {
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
    printf("taken down cleanly, %.0f MB\n", megabytes());
    fflush(stdout);
    _exit(0);
}
