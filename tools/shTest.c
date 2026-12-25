/*
 * SwapHost - the switch and the table, checked without a plug-in.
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

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "shSwitch.h"
#include "shGrow.h"
#include "shKnown.h"
#include "shMonitor.h"
#include "shTable.h"

#define FRAMES    (64u)

static int       gFailed;

static void check(bool ok, const char * what) {
    printf("%s  %s\n", ok ? "ok    " : "FAILED", what);
    gFailed += ok ? 0 : 1;
}

static tShSwitch gSwitch;
static float     gLeft[FRAMES], gRight[FRAMES];

static void block(const tShSwitchHow * how, const tShEvent * events, uint32_t count) {
    sh_switch_begin(&gSwitch, how, events, count, FRAMES);

    for (uint32_t f = 0; f < FRAMES; f++) {
        gLeft[f] = gRight[f] = 1.0f;
    }

    sh_switch_end(&gSwitch, how, gLeft, gRight, FRAMES);
}

static bool gave(tShEventKind kind, int key) {
    for (uint32_t i = 0; i < gSwitch.outCount; i++) {
        if ((gSwitch.out[i].kind == kind) && (gSwitch.out[i].key == key)) {
            return true;
        }
    }

    return false;
}

static void test_switch(void) {
    tShSwitchHow how    = {true, 0.0f, 100u, 100u, 200u, -1, 0u, false};
    tShEvent     on38 = {eShNoteOn, 0u, 0u, 38u, 0.8f}, on50 = {eShNoteOn, 3u, 0u, 50u, 0.8f}, off38 = {eShNoteOff, 5u, 0u, 38u, 0.0f};
    tShEvent     bend   = {eShControl, 0u, 0u, 129u, 0.75f};
    bool         quiet  = true;

    sh_switch_init(&gSwitch);
    block(&how, &on38, 1u);
    check(gave(eShNoteOn, 38) && (gLeft[FRAMES - 1u] == 1.0f), "a note goes straight through at full level");
    sh_switch_ask(&gSwitch, 7);
    block(&how, &bend, 1u);
    check(sh_switch_take(&gSwitch) == -1, "nothing is asked of the main thread before it is silent");
    block(&how, NULL, 0u);
    block(&how, NULL, 0u);
    check(gave(eShNoteOff, 38), "the sounding note is released first");
    check(sh_switch_take(&gSwitch) == 7, "the program is asked for");
    block(&how, &on50, 1u);
    check(!gave(eShNoteOn, 50), "a note during the switch is kept back");
    sh_switch_finished(&gSwitch);

    int          waited = 0;

    while ((waited < 20) && !gave(eShNoteOn, 38)) {
        block(&how, NULL, 0u);
        waited++;
        quiet = quiet && (gave(eShNoteOn, 38) || (gLeft[FRAMES - 1u] == 0.0f));
    }
    check((waited >= 4) && (waited <= 6), "it settles for as long as it was told");
    check(quiet, "silent until then");
    check(gave(eShNoteOn, 50) && gave(eShControl, 129), "both held notes and the bend are sent again");
    block(&how, &off38, 1u);
    block(&how, NULL, 0u);
    check(gLeft[FRAMES - 1u] == 1.0f, "back at full level");
    check(!sh_switch_busy(&gSwitch), "and done");

    // the newest of several
    sh_switch_ask(&gSwitch, 1);

    for (int i = 0; i < 3; i++) {
        block(&how, NULL, 0u);
    }

    check(!gave(eShNoteOff, 38), "a note let go is not released twice");
    check(sh_switch_take(&gSwitch) == 1, "a first program");
    sh_switch_ask(&gSwitch, 2);
    sh_switch_ask(&gSwitch, 3);
    sh_switch_finished(&gSwitch);
    block(&how, NULL, 0u);
    check(sh_switch_take(&gSwitch) == 3, "then the newest asked for meanwhile");

    // a warm-up note
    how.warmNote = 60;
    sh_switch_finished(&gSwitch);
    block(&how, NULL, 0u);
    check(gave(eShNoteOn, 60) && (gLeft[0] == 0.0f), "the warm-up note plays, unheard");
    waited       = 0;

    while ((waited++ < 20) && !gave(eShNoteOff, 60)) {
        block(&how, NULL, 0u);
    }
    check(gave(eShNoteOff, 60) && gave(eShNoteOn, 50), "and is let go as the held note comes back");

    // no fade, a floor
    how          = (tShSwitchHow){
        false, 0.0f, 100u, 100u, 0u, -1, 0u, false
    };
    block(&how, NULL, 0u);
    block(&how, NULL, 0u);
    block(&how, NULL, 0u);
    sh_switch_ask(&gSwitch, 9);
    block(&how, NULL, 0u);
    check((sh_switch_take(&gSwitch) == 9) && (gLeft[FRAMES - 1u] == 1.0f), "with Fade off it is asked for at once, at full level");
}

static void test_return(void) {
    tShSwitchHow how = {true, 0.0f, 64u, 256u, 0u, -1, 1000u, false};
    tShEvent     on38 = {eShNoteOn, 0u, 0u, 38u, 0.8f}, bar[2] = {{eShNoteOff, 10u, 0u, 38u, 0.0f}, {eShNoteOn, 10u, 0u, 40u, 0.8f}};

    for (int turn = 0; turn < 2; turn++) {
        how.newNotesOnly = turn == 1;
        sh_switch_init(&gSwitch);
        block(&how, &on38, 1u);
        sh_switch_ask(&gSwitch, 1);

        for (int i = 0; i < 3; i++) {
            block(&how, NULL, 0u);
        }

        (void)sh_switch_take(&gSwitch);
        sh_switch_finished(&gSwitch);
        block(&how, NULL, 0u);
        block(&how, NULL, 0u);

        if (turn == 0) {
            check(!gave(eShNoteOn, 38) && (gLeft[FRAMES - 1u] == 0.0f), "it waits, silent, for the beat");
            how.returnFrames = 10u;
            block(&how, bar, 2u);
            check(gave(eShNoteOn, 40) && !gave(eShNoteOn, 38) && (sh_switch_notes(&gSwitch, eShNoteOn) == 1u) && (gSwitch.out[gSwitch.outCount - 1u].offset == 10u),
                  "on the beat only what is held from there on, once");
        } else {
            check(!gave(eShNoteOn, 38), "with New, a held note stays out");
            block(&how, bar, 2u);
            check(gave(eShNoteOn, 40), "and the next one plays");
            check(fabsf(gLeft[FRAMES - 1u] - 0.75f) < 0.02f, "coming up over its own length");
        }
    }
}

static void test_table(void) {
    tShTable * a = (tShTable *)calloc(1, sizeof(tShTable)), * b = (tShTable *)calloc(1, sizeof(tShTable));
    size_t     len  = 0u;
    int        now  = 0;

    snprintf(a->path, sizeof(a->path), "/x/Some Plug-in.vst3");
    a->current = 5;
    sh_blob_copy(&a->live, "live", 4u);
    sh_blob_copy(&a->program[5].state, "five!", 5u);
    sh_blob_copy(&a->program[127].state, "last", 4u);
    snprintf(a->program[5].name, sizeof(a->program[5].name), "Congas");
    uint8_t *  all  = sh_table_write(a, &len);

    check(  sh_table_read(b, all, len) && (strcmp(a->path, b->path) == 0) && (b->current == 5) && (b->live.len == 4u)
         && (strcmp(b->program[5].name, "Congas") == 0) && (memcmp(b->program[127].state.data, "last", 4u) == 0) && (b->program[0].state.data == NULL),
            "a table reads back as it was written");
    check(sh_table_read_current(all, len, &now) && (now == 5), "its current program by itself");
    bool       held = true;

    for (size_t cut = 0; cut < len; cut++) {
        held = held && !sh_table_read(b, all, cut) && (b->current == 5) && (b->program[5].state.len == 5u);
    }

    check(held, "one cut short anywhere is refused, and what was there stays");
    free(all);
    sh_table_clear(a);
    sh_table_clear(b);
    free(a);
    free(b);
}

static void test_known(void) {
    const tShKnown * slow = sh_known("/Library/Audio/Plug-Ins/VST3/Vavra.vst3");

    check((slow != NULL) && (slow->kind == eShKnownSlow) && (slow->amount == 500), "a known plug-in is found by its file's name");
    check((sh_known("/x/Maker/LegacyCell.vst3") != NULL) && (sh_known("LegacyCell") != NULL), "in any folder, or by the name alone");
    check((sh_known("/x/VavraFX.vst3") == NULL) && (sh_known("/x/Kontakt 8.vst3") == NULL) && (sh_known("") == NULL), "and one like it is not taken for it");
}

static double grown(double perChange, double swing) {    // after 60 changes
    tShGrow g;

    sh_grow_clear(&g);

    for (int i = 0; i < 60; i++) {
        (void)sh_grow_change(&g, 1000.0 + (perChange * i) + (((i * 7) % 5) * swing));
    }

    return sh_grow_leaking(&g);
}

static void test_grow(void) {
    tShGrow g;

    check(fabs(grown(2.5, 0.0) - 75.0) < 0.01, "a steady leak is told, by how much");
    check(grown(2.5, 200.0) > 0.0, "also where the programs differ in size");
    check((grown(0.0, 200.0) == 0.0) && (grown(0.3, 0.0) == 0.0) && (grown(-3.0, 0.0) == 0.0), "a steady, slow or falling one is not a leak");
    sh_grow_clear(&g);

    for (int i = 0; i < 60; i++) {
        (void)sh_grow_change(&g, (i < 25) ? 1000.0 : 3000.0);
    }

    check(sh_grow_leaking(&g) == 0.0, "nor is one large step");
}

static void test_monitor(void) {
    static tShMonitor m;
    tShMonitorBlock   b = {0.01, 0.002, 480u, true, true, false, 120.0, 4};
    struct timespec   from, to;

    sh_monitor_init(&m);
    check(m.asked == -1, "no program change yet");

    for (int i = 0; i < 1000; i++) {
        (void)sh_monitor_block(&m, &b);
    }

    check((fabs(m.load - 0.2) < 0.001) && (fabs(m.worst - 0.2) < 1e-9) && (m.late == 0u), "a fifth of each block is 20%");
    b.took  = 0.015;
    check(sh_monitor_block(&m, &b) && (m.late == 1u) && (m.lateProgram == 4) && (fabs(m.worst - 1.5) < 1e-9), "a late block is counted, with its program");
    b.timed = false;
    check(!sh_monitor_block(&m, &b) && (m.late == 1u), "off line none is");
    sh_monitor_clear(&m);
    b.timed = true;
    b.took  = 0.002;
    (void)sh_monitor_block(&m, &b);
    check((m.late == 0u) && (fabs(m.worst - 0.2) < 1e-9) && (m.load > 0.1), "clearing leaves the CPU as it is");
    sh_monitor_changes(&m, 5.0);
    check(m.wait == 0.0, "a change with nothing playing waited for nobody");
    sh_monitor_wants(&m, 5.0);
    sh_monitor_changes(&m, 5.25);
    check((fabs(m.wait - 0.25) < 1e-9) && (fabs(m.waitWorst - 0.25) < 1e-9), "how long the host kept a change waiting");

    clock_gettime(CLOCK_MONOTONIC, &from);

    for (int i = 0; i < 1000000; i++) {
        (void)sh_monitor_block(&m, &b);
    }

    clock_gettime(CLOCK_MONOTONIC, &to);
    printf("        a block's monitoring: %.1f ns\n", (((double)(to.tv_sec - from.tv_sec) * 1e9) + (double)(to.tv_nsec - from.tv_nsec)) / 1e6);
}

int main(void) {
    test_grow();
    test_known();
    test_monitor();
    test_switch();
    test_return();
    test_table();
    printf("%s\n", (gFailed == 0) ? "all passed" : "SOME FAILED");
    return (gFailed == 0) ? 0 : 1;
}
