/*
 * SwapHost - the VST3 plug-in it hosts.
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
// Notes: Docs/code-notes/shHost.md - "// notes §k" refers there.

#ifndef SH_HOST_H
#define SH_HOST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "shSwitch.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tShHost tShHost;

typedef struct {
    bool    playing, recording;
    double  tempo;
    double  beat;             // quarter notes at the block's first sample
    double  barStart;
    bool    cycle;
    double  cycleStart, cycleEnd;
    int     timeSigNum, timeSigDen;
    int64_t sample;
    int64_t continuous;
} tShTime;

// Main thread, all but the two at the end
tShHost * sh_host_create(const char * bundle, bool effect, char * error, size_t errorLen);   // effect: the kind preferred where a bundle has both
void sh_host_destroy(tShHost * h);
bool sh_host_start(tShHost * h, double rate, uint32_t maxBlock, bool offline);               // again for another rate or block
void sh_host_stop(tShHost * h);
const char * sh_host_name(const tShHost * h);
uint32_t sh_host_latency(tShHost * h);
bool sh_host_set_state(tShHost * h, const uint8_t * data, size_t len); // notes §2
uint8_t * sh_host_get_state(tShHost * h, size_t * len);                // the caller frees
bool sh_host_find(const char * bundle, char * out, size_t len);        // there, or one of its name in the plug-in folders. notes §8
void sh_host_tick(tShHost * h);                                        // what it says while it plays, to its window
bool sh_host_take_latency_change(tShHost * h);

// notes §3: its window, over the host's; closed when it is shut by hand, from inside the closing: close_window is to follow
void sh_host_title(tShHost * h, const char * title);    // its window's, if it is open
bool sh_host_open_window(tShHost * h, const char * title, void (*closed)(void * user), void * user);
void sh_host_close_window(tShHost * h);
bool sh_host_window_open(const tShHost * h);

// Audio thread
void sh_host_process(tShHost * h, const tShTime * time, const tShEvent * events, uint32_t count, const float * inL, const float * inR, float * outL, float * outR, uint32_t frames);
void sh_host_silence(tShHost * h);   // the next block releases every note itself

#ifdef __cplusplus
}
#endif

#endif
