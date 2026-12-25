/*
 * SwapHost - one switch from a program to another, on the audio thread.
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
// Notes: Docs/code-notes/shSwitch.md - "// notes §k" refers there.

#include "shSwitch.h"

#define WARM_VELOCITY    (0.8f)

void sh_switch_init(tShSwitch * s) {
    atomic_init(&s->asked, -1);
    atomic_init(&s->request, -1);
    atomic_init(&s->done, false);
    atomic_init(&s->phase, eShPlaying);
    s->gain       = 1.0f;
    s->settleLeft = 0u;
    s->warming    = -1;
    s->requested  = false;
    s->outCount   = 0u;
    sh_switch_forget(s);

    for (int c = 0; c < SH_CONTROLS; c++) {
        s->control[c] = -1.0f;
    }
}

void sh_switch_forget(tShSwitch * s) {
    for (int c = 0; c < 16; c++) {
        for (int k = 0; k < 128; k++) {
            s->held[c][k] = 0.0f;
        }
    }
}

void sh_switch_ask(tShSwitch * s, int program) {
    atomic_store(&s->asked, program);
}

bool sh_switch_busy(tShSwitch * s) {
    int phase = atomic_load(&s->phase);

    return (atomic_load(&s->asked) >= 0) || ((phase != eShPlaying) && (phase != eShUp));
}

int sh_switch_take(tShSwitch * s) {
    return atomic_exchange(&s->request, -1);
}

void sh_switch_finished(tShSwitch * s) {
    atomic_store(&s->done, true);
}

static void give(tShSwitch * s, tShEvent event) {
    if (s->outCount < SH_EVENTS_MAX) {
        s->out[s->outCount++] = event;
    }
}

static void give_held(tShSwitch * s, tShEventKind kind, uint32_t offset) {
    for (int c = 0; c < 16; c++) {
        for (int k = 0; k < 128; k++) {
            if (s->held[c][k] > 0.0f) {
                give(s, (tShEvent){kind, offset, (uint8_t)c, (uint8_t)k, (kind == eShNoteOn) ? s->held[c][k] : 0.0f});
            }
        }
    }
}

static void give_controls(tShSwitch * s) {
    for (int c = 0; c < SH_CONTROLS; c++) {
        if (s->control[c] >= 0.0f) {
            give(s, (tShEvent){eShControl, 0u, 0u, (uint8_t)c, s->control[c]});
        }
    }
}

static void remember(tShSwitch * s, const tShEvent * e) {
    switch (e->kind) {
        case eShNoteOn:
            s->held[e->channel & 15][e->key & 127] = e->value;
            break;

        case eShNoteOff:
            s->held[e->channel & 15][e->key & 127] = 0.0f;
            break;

        case eShControl:

            if (e->key < SH_CONTROLS) {
                s->control[e->key] = e->value;
            }
            break;

        default:
            break;
    }
}

void sh_switch_begin(tShSwitch * s, const tShSwitchHow * how, const tShEvent * events, uint32_t count, uint32_t frames) {
    int phase = atomic_load(&s->phase);

    s->outCount = 0u;

    if (((phase == eShPlaying) || (phase == eShUp)) && (atomic_load(&s->asked) >= 0)) {
        phase = eShDown;
    }

    if ((phase == eShDown) && (!how->fade || (s->gain <= how->floor))) {
        give_held(s, eShNoteOff, 0u);
        s->requested = false;
        phase        = eShSwap;
    } else if ((phase == eShSwap) && s->requested && atomic_exchange(&s->done, false)) {
        s->settleLeft = how->settleFrames;
        phase         = eShSettle;

        if (how->warmNote >= 0) {
            s->warming = how->warmNote & 127;
            give(s, (tShEvent){eShNoteOn, 0u, 0u, (uint8_t)s->warming, WARM_VELOCITY});
        }
    }

    if ((phase == eShSettle) && (atomic_load(&s->asked) >= 0)) {   // a newer one: straight on to it
        s->requested = false;
        phase        = eShSwap;
    }
    bool     resumes = (phase == eShSettle) && (s->settleLeft == 0u) && (how->newNotesOnly || (how->returnFrames < frames));
    uint32_t at      = how->newNotesOnly ? 0u : how->returnFrames;
    uint32_t next    = 0u;

    if ((s->warming >= 0) && (phase != eShSettle)) {     // a newer program took over
        give(s, (tShEvent){eShNoteOff, 0u, 0u, (uint8_t)s->warming, 0.0f});
        s->warming = -1;
    }

    if (resumes) {
        if (s->warming >= 0) {
            give(s, (tShEvent){eShNoteOff, 0u, 0u, (uint8_t)s->warming, 0.0f});
            s->warming = -1;
        }

        if (how->newNotesOnly) {
            sh_switch_forget(s);
        }

        while ((next < count) && (events[next].offset <= at)) {    // notes §4: what starts there comes back with the rest
            remember(s, &events[next++]);
        }
        give_controls(s);
        give_held(s, eShNoteOn, at);
        phase = eShUp;
    } else if (phase == eShSettle) {
        s->settleLeft -= (s->settleLeft > frames) ? frames : s->settleLeft;
    }
    bool hears = (phase == eShPlaying) || (phase == eShDown) || (phase == eShUp);

    for (uint32_t i = next; i < count; i++) {
        remember(s, &events[i]);

        if (hears) {
            give(s, events[i]);
        }
    }

    atomic_store(&s->phase, phase);
}

void sh_switch_end(tShSwitch * s, const tShSwitchHow * how, float * left, float * right, uint32_t frames) {
    int      phase = atomic_load(&s->phase);
    bool     low   = how->fade && ((phase == eShDown) || (phase == eShSwap) || (phase == eShSettle));
    float    to    = low ? how->floor : 1.0f;
    uint32_t over  = low ? how->fadeFrames : how->riseFrames;
    float    step  = (over > 0u) ? (1.0f / (float)over) : 1.0f;

    if ((s->gain != 1.0f) || (to != 1.0f)) {
        for (uint32_t f = 0; f < frames; f++) {
            if (s->gain > to) {
                s->gain = ((s->gain - step) > to) ? (s->gain - step) : to;
            } else if (s->gain < to) {
                s->gain = ((s->gain + step) < to) ? (s->gain + step) : to;
            }
            left[f] *= s->gain;

            if (right != left) {
                right[f] *= s->gain;
            }
        }
    }

    if ((phase == eShSwap) && !s->requested) {   // the plug-in has had its note offs
        s->requested = true;
        atomic_store(&s->done, false);
        atomic_store(&s->request, atomic_exchange(&s->asked, -1));
    } else if ((phase == eShUp) && (s->gain >= 1.0f)) {
        atomic_store(&s->phase, eShPlaying);
    }
}

uint32_t sh_switch_notes(const tShSwitch * s, tShEventKind kind) {
    uint32_t n = 0u;

    for (uint32_t i = 0; i < s->outCount; i++) {
        n += (s->out[i].kind == kind) ? 1u : 0u;
    }

    return n;
}
