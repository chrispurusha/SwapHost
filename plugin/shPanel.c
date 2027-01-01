/*
 * SwapHost - its window: the programs, the log, the settings.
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
// Notes: Docs/code-notes/shPanel.md - "// notes §k" refers there.

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "synthlibDefs.h"
#include "synthlibGlobals.h"
#include "synthlibTypes.h"
#include "synthlibVersion.h"
#include "synthlibPanelView.h"
#include "synthlibPanelUi.h"
#include "synthlibNameField.h"
#include "synthlibUndo.h"
#include "buttonPress.h"
#include "contextMenu.h"
#include "alertDialog.h"
#include "tooltip.h"
#include "shHelp.h"
#include "shPlugin.h"
#include "shPlatform.h"

#define MARGIN           (16.0)
#define STRIP_TOP        (48.0)
#define STRIP_H          (44.0)
#define TABS_TOP         (STRIP_TOP + STRIP_H + 8.0)
#define TAB_H            (18.0)
#define GRID_TOP         (TABS_TOP + TAB_H + 10.0)
#define GRID_ROWS        (8)
#define GRID_COLUMNS     (4)
#define CELL_H           (22.0)
#define GRID_H           (GRID_ROWS * CELL_H)
#define CELL_GAP         (4.0)
#define CELL_W           ((CANVAS_W - (2.0 * MARGIN) - ((GRID_COLUMNS - 1) * CELL_GAP)) / GRID_COLUMNS)
#define BUTTON_TEXT      (12.0)
#define PER_PAGE         (GRID_ROWS * GRID_COLUMNS)
#define PAGES            (SH_PROGRAMS / PER_PAGE)
#define LOG_PAGE         (PAGES)
#define MONITOR_PAGE     (PAGES + 1)
#define MONITOR_ROW_H    (21.0)
#define MONITOR_WORDS    (104.0)
#define LOG_ROWS         (12)
#define LOG_ROW_H        (GRID_H / LOG_ROWS)
#define SECTIONS_TOP     (GRID_TOP + GRID_H + 14.0)

#define COLOUR_PLUGIN    (tRgb){0.95, 0.80, 0.35}
#define COLOUR_NOW       (tRgb){0.92, 0.58, 0.35}
#define COLOUR_USED      (tRgb){0.45, 0.72, 0.90}
#define ITEM             (tRgb)RGB_GREY_3
#define END_OF_MENU      (tMenuItem){NULL, (tRgb)RGB_BLACK, NULL, 0, NULL, 0, 0.0, NULL}

static int                gPage;
static uint32_t           gBack;              // log lines scrolled back from the newest
static void *             gFor;               // the copy a menu was opened on
static int                gProgram;           // ... and the program
static int                gNaming = -1;
static tSynthLibNameField gName;

// ---- What a press does ------------------------------------------------------------------------------------------

static void chosen(void * inst, const char * path) {
    const char * name = strrchr(path, '/');

    if ((name == NULL) || (strcmp(name, "/SwapHost.vst3") != 0)) {
        (void)sh_engine_load(sh_plugin_engine(inst), path);
    }
}

// After the press has ended: the file window runs a loop of its own, and so may a hosted plug-in's window
static void choose_plugin(void * inst, int number) {
    (void)number;
    sh_choose_plugin(chosen, inst);
}

static void show_window(void * inst, int open) {
    (void)sh_engine_window(sh_plugin_engine(inst), open != 0);
}

static void edit_program(void * inst, int program) {
    sh_engine_edit(sh_plugin_engine(inst), program);
}

static void go_to(void * inst, int program) {
    (void)sh_engine_ask(sh_plugin_engine(inst), program);
}

static void store(void * inst, int program) {
    sh_engine_store(sh_plugin_engine(inst), program);
}

static void clear(void * inst, int program) {
    sh_engine_clear(sh_plugin_engine(inst), program);
}

static void name_done(void * context, const char * name) {
    (void)context;

    if (gNaming >= 0) {
        sh_main_hold();
        sh_engine_rename(sh_plugin_engine(gFor), gNaming, name);
        sh_main_release();
    }
    gNaming = -1;
}

static void action_store(int index) {
    (void)index;
    sh_at_once(store, gFor, gProgram);
}

static void action_edit(int index) {
    (void)index;
    sh_at_once(edit_program, gFor, gProgram);
}

static void action_rename(int index) {
    (void)index;
    gNaming = gProgram;
    synthlib_name_field_begin(&gName, sh_engine_name(sh_plugin_engine(gFor), gProgram));
}

static void action_clear(int index) {
    (void)index;
    sh_at_once(clear, gFor, gProgram);
}

static void program_menu(void * inst, int program, tCoord at) {
    static tMenuItem items[5];
    int              n = 0;

    gFor       = inst;
    gProgram   = program;

    if (sh_engine_used(sh_plugin_engine(inst), program)) {
        items[n++] = (tMenuItem){
            "Edit...", ITEM, action_edit, 0, NULL, 0, 0.0, NULL
        };
    }
    items[n++] = (tMenuItem){
        "Store Here", ITEM, action_store, 0, NULL, 0, 0.0, NULL
    };

    if (sh_engine_used(sh_plugin_engine(inst), program)) {
        items[n++] = (tMenuItem){
            "Rename...", ITEM, action_rename, 0, NULL, 0, 0.0, NULL
        };
        items[n++] = (tMenuItem){
            "Clear", ITEM, action_clear, 0, NULL, 0, 0.0, NULL
        };
    }
    items[n]   = END_OF_MENU;
    open_context_menu(at, items, 0, 0.0);
}

// ---- Where everything is ----------------------------------------------------------------------------------------

static tRectangle strip_button(int i) {    // from the right
    static const double width[3] = {60.0, 100.0, 100.0};
    double              x        = CANVAS_W - MARGIN - 10.0;

    for (int k = 0; k <= i; k++) {
        x -= width[k] + ((k > 0) ? 8.0 : 0.0);
    }

    return (tRectangle){{
                            x, STRIP_TOP + 12.0
                        }, {
                            width[i], 20.0
                        }
    };
}

static tRectangle tab_rect(int page) {
    return (tRectangle){{
                            MARGIN + (page * 82.0), TABS_TOP
                        }, {
                            76.0, TAB_H
                        }
    };
}

static tRectangle log_button(int i) {
    return (tRectangle){{
                            CANVAS_W - MARGIN - 60.0 - (i * 68.0), TABS_TOP
                        }, {
                            60.0, TAB_H
                        }
    };
}

static tRectangle cell_rect(int i) {       // down each column
    return (tRectangle){{
                            MARGIN + ((i / GRID_ROWS) * (CELL_W + CELL_GAP)), GRID_TOP + ((i % GRID_ROWS) * CELL_H)
                        }, {
                            CELL_W, CELL_H - 3.0
                        }
    };
}

static tRectangle edit_rect(tRectangle cell) {    // the icon that opens the plug-in's window on a program
    return (tRectangle){{
                            cell.coord.x + cell.size.w - 22.0, cell.coord.y
                        }, {
                            22.0, cell.size.h
                        }
    };
}

static bool inside(tRectangle r, tCoord at) {
    return (at.x >= r.coord.x) && (at.x < (r.coord.x + r.size.w)) && (at.y >= r.coord.y) && (at.y < (r.coord.y + r.size.h));
}

static int cell_at(tCoord at) {
    for (int i = 0; (gPage < PAGES) && (i < PER_PAGE); i++) {
        if (inside(cell_rect(i), at)) {
            return (gPage * PER_PAGE) + i;
        }
    }

    return -1;
}

// ---- Drawn ------------------------------------------------------------------------------------------------------

static void say(double x, double y, double h, tRgb colour, const char * text) {
    set_rgb_colour(colour);
    render_text(mainArea, (tRectangle){{x, y}, {BLANK_SIZE, h}}, text);
}

static void button(tRectangle r, const char * text, tRgb colour, tRgb textColour) {
    draw_button(mainArea, r, "", colour);
    say(r.coord.x + DRAW_BUTTON_MARGIN + ((r.size.w - get_text_width(text, BUTTON_TEXT, eNoCache)) / 2.0),
        r.coord.y + DRAW_BUTTON_MARGIN + ((r.size.h - BUTTON_TEXT) / 2.0), BUTTON_TEXT, textColour, text);
}

static void draw_strip(tShEngine * e, double settle) {
    const char * name    = sh_engine_plugin(e);
    const char * problem = sh_engine_problem(e);
    double       last = sh_engine_last_seconds(e), whole = sh_engine_whole_seconds(e, sh_engine_current(e));
    char         line[200], care[160];

    sh_engine_warning(e, settle, care, sizeof(care));
    synthlib_panel_ui_draw_card((tRectangle){{MARGIN, STRIP_TOP}, {CANVAS_W - (2.0 * MARGIN), STRIP_H}}, NULL, COLOUR_PLUGIN);
    say(MARGIN + 10.0, STRIP_TOP + 8.0, 14.0, COLOUR_PLUGIN, (name[0] != '\0') ? name : "No plug-in chosen");

    if (problem[0] != '\0') {
        snprintf(line, sizeof(line), "%s", problem);
    } else if (sh_engine_switching(e)) {
        snprintf(line, sizeof(line), "Switching...");
    } else if (care[0] != '\0') {
        snprintf(line, sizeof(line), "%s", care);
    } else if (whole > 0.0) {
        snprintf(line, sizeof(line), "Program %d: in after %.0f ms, sounding again after %.0f ms", sh_engine_current(e) + 1, last * 1000.0, whole * 1000.0);
    } else if (last > 0.0) {
        snprintf(line, sizeof(line), "Program %d, in after %.0f ms", sh_engine_current(e) + 1, last * 1000.0);
    } else {
        snprintf(line, sizeof(line), "Program %d", sh_engine_current(e) + 1);
    }
    say(MARGIN + 10.0, STRIP_TOP + 27.0, 11.0, ((problem[0] != '\0') || ((care[0] != '\0') && !sh_engine_switching(e))) ? (tRgb)RGB_ORANGE_1 : (tRgb)RGB_GREY_7, line);
    tooltip_at((tRectangle){{MARGIN, STRIP_TOP}, {CANVAS_W - (2.0 * MARGIN), STRIP_H}},
               "The plug-in inside, and the last change\n\"In after\" is how long the new sound took to load; \"sounding again after\" adds the fade, the wait and Settle. "
               "Orange is a warning: see Help, Times and Warnings.");
    button(strip_button(0), "Store", COLOUR_NOW, (tRgb)RGB_BLACK);
    button(strip_button(1), sh_engine_window_open(e) ? "Hide Plug-in" : "Show Plug-in", COLOUR_PLUGIN, (tRgb)RGB_BLACK);
    button(strip_button(2), "Choose Plug-in", COLOUR_PLUGIN, (tRgb)RGB_BLACK);
    tooltip_at(strip_button(0), "Store\nKeeps the plug-in's sound as it stands in the program you are on, over what was there.");
    tooltip_at(strip_button(1), "The plug-in's window\nOpens or closes the hosted plug-in's own window, to set a sound in it.");
    tooltip_at(strip_button(2), "Choose Plug-in\nPicks the VST3 to host. Each program is a sound of that one plug-in.");
}

static void draw_edit(tRectangle cell, bool open, tRgb colour) {    // a small window, filled while it is open
    tRectangle r = edit_rect(cell);
    double     x = r.coord.x + 5.0, y = r.coord.y + 4.5, w = 13.0, h = 10.0;

    set_rgb_colour(colour);
    render_rectangle(mainArea, (tRectangle){{x, y}, {w, open ? h : 3.0}});

    if (!open) {
        render_rectangle(mainArea, (tRectangle){{x, y}, {1.0, h}});
        render_rectangle(mainArea, (tRectangle){{x + w - 1.0, y}, {1.0, h}});
        render_rectangle(mainArea, (tRectangle){{x, y + h - 1.0}, {w, 1.0}});
    }
}

static void tip_program(tShEngine * e, int program, tRectangle cell, bool used) {
    char text[320];

    if (!tooltip_wanted(cell) || (program == gNaming)) {
        return;
    }

    if (used) {
        snprintf(text, sizeof(text), "%d %s\nA click puts this sound in, as a program change from the host does. The time is how long its last change took until it sounded again. "
                 "Right-click to store over it, name it or clear it.", program + 1, sh_engine_name(e, program));
    } else {
        snprintf(text, sizeof(text), "%d, empty\nA click offers to store the plug-in's sound here. A host's program change to an empty program does nothing.", program + 1);
    }
    tooltip_at(cell, text);

    if (used) {
        tooltip_at(edit_rect(cell), "Edit\nGoes to this program and opens the plug-in's window on it. Another click closes the window.");
    }
}

static void draw_programs(tShEngine * e) {
    char text[80];

    for (int i = 0; i < PER_PAGE; i++) {
        int        program = (gPage * PER_PAGE) + i;
        bool       used = sh_engine_used(e, program), now = program == sh_engine_current(e);
        tRectangle r       = cell_rect(i);

        set_rgb_colour(now ? COLOUR_NOW : (used ? synthlib_button_off_colour(COLOUR_USED) : (tRgb)RGB_GREY_2));
        render_rectangle(mainArea, r);
        snprintf(text, sizeof(text), "%d", program + 1);
        say(r.coord.x + 5.0, r.coord.y + 4.0, 11.0, now ? (tRgb)RGB_BLACK : (tRgb)RGB_GREY_7, text);

        if (program == gNaming) {
            synthlib_name_field_draw(&gName, mainArea, r.coord.x + 34.0, r.coord.y + 3.0, 13.0, "MMMMMMMMMMMMMM", sh_engine_name(e, program));
        } else if (used) {
            tRectangle words = r;

            words.size.w -= 24.0;

            if (sh_engine_whole_seconds(e, program) > 0.0) {    // its last change: shEngine notes §7
                double wide;

                snprintf(text, sizeof(text), "%.0f ms", sh_engine_whole_seconds(e, program) * 1000.0);
                wide          = get_text_width(text, 10.0, eNoCache);
                words.size.w -= wide + 6.0;
                say(r.coord.x + r.size.w - 26.0 - wide, r.coord.y + 5.0, 10.0, now ? (tRgb)RGB_BLACK : (tRgb)RGB_GREY_7, text);
            }
            draw_edit(r, now && sh_engine_window_open(e), now ? (tRgb)RGB_BLACK : (tRgb)RGB_GREY_7);
            render_clip_begin(words);
            say(r.coord.x + 34.0, r.coord.y + 4.0, 11.0, now ? (tRgb)RGB_BLACK : (tRgb)RGB_WHITE, sh_engine_name(e, program));
            render_clip_end();
        }
        tip_program(e, program, r, used);
    }
}

static void draw_log(tShEngine * e) {
    tShLog *   log   = sh_engine_log(e);
    uint32_t   count = sh_log_count(log);
    uint32_t   most  = (count > LOG_ROWS) ? (count - LOG_ROWS) : 0u;
    tRectangle all   = {{MARGIN, GRID_TOP}, {CANVAS_W - (2.0 * MARGIN), GRID_H}};
    tShLogLine line;
    char       text[200];

    gBack = (gBack < most) ? gBack : most;
    set_rgb_colour((tRgb)RGB_GREY_2);
    render_rectangle(mainArea, all);

    if (count == 0u) {
        say(MARGIN + 10.0, GRID_TOP + 8.0, 12.0, (tRgb)RGB_GREY_7, atomic_load(&log->on) ? "Nothing has happened yet." : "The log is off. Turn it on at the right.");
        return;
    }

    for (uint32_t row = 0; (row < LOG_ROWS) && ((gBack + row) < count); row++) {     // the newest at the bottom
        uint32_t back = gBack + row;
        double   y    = GRID_TOP + (((count < LOG_ROWS) ? (count - 1u - row) : (LOG_ROWS - 1u - row)) * LOG_ROW_H);

        if (sh_log_line(log, back, &line)) {
            sh_log_text(&line, text, sizeof(text));
            say(MARGIN + 8.0, y + 2.0, 10.5, (line.kind == eShLogLate) || (line.kind == eShLogNotLoaded) || (line.kind == eShLogRefused) || (line.kind == eShLogCare) || (line.kind == eShLogGrown) ? (tRgb)RGB_ORANGE_1 : (tRgb)RGB_WHITE, text);
        }
    }

    if (most > 0u) {
        double h = GRID_H * LOG_ROWS / count, top = (GRID_H - h) * (1.0 - ((double)gBack / most));

        set_rgb_colour((tRgb)RGB_GREY_5);
        render_rectangle(mainArea, (tRectangle){{MARGIN + all.size.w - 6.0, GRID_TOP + top}, {4.0, h}});
    }
}

// ---- What it costs, and the host. shMonitor notes ---------------------------------------------------------------

static const tSynthLibHelp kFacts[] = {   // what each figure of the monitor means
    {NULL, "CPU",            "How much of each block's time this copy and its plug-in take, now and at most. Orange over 80%: near 100% the sound breaks up."                            },
    {NULL, "Late blocks",    "Blocks that took longer to make than they last, each perhaps heard as a click. None is right; otherwise the last one and its program."                     },
    {NULL, "Last change",    "How long the last change took: the new sound's loading, then everything up to its sounding again."                                                         },
    {NULL, "Slowest",        "The program whose last change took longest. Its clip wants its program change the earliest."                                                               },
    {NULL, "Kept waiting",   "How long a change stood in line before it began: for the host, or for other copies changing at once. Orange over 250 ms."                                  },
    {NULL, "Latency",        "The delay the hosted plug-in asks for, passed on to the host, which makes up for it."                                                                      },
    {NULL, "Host",           "The program this copy runs in."                                                                                                                            },
    {NULL, "Audio",          "The sample rate, and how many samples the host asks for at a time. Small blocks leave less time for each."                                                 },
    {NULL, "Now",            "What the host is doing, and its tempo, which fades set in note lengths follow."                                                                            },
    {NULL, "Program change", "The last one the host sent, by MIDI or by Program Select. None while clips play means that the host is not passing them on. Orange: that program is empty."},
    {NULL, "Host's memory",  "What the whole host uses, every plug-in in it. Growth with each change that never comes back is a leak somewhere."                                         },
};

static void fact(int column, int row, const char * what, tRgb colour, const char * text) {
    double     x = MARGIN + 10.0 + (column * ((CANVAS_W - (2.0 * MARGIN)) / 2.0)), y = GRID_TOP + 28.0 + (row * MONITOR_ROW_H);
    tRectangle area = {{x, y - 3.0}, {((CANVAS_W - (2.0 * MARGIN)) / 2.0) - 20.0, MONITOR_ROW_H}};
    char       tip[320];

    say(x, y, 11.0, (tRgb)RGB_GREY_7, what);
    say(x + MONITOR_WORDS, y, 11.0, colour, text);

    if (tooltip_wanted(area)) {
        const char * help = synthlib_help_find(kFacts, sizeof(kFacts) / sizeof(kFacts[0]), NULL, NULL, what);

        snprintf(tip, sizeof(tip), "%s\n%s", what, (help != NULL) ? help : "");
        tooltip_at(area, tip);
    }
}

static tRgb care_if(bool care) {
    return care ? (tRgb)RGB_ORANGE_1 : (tRgb)RGB_WHITE;
}

static void ago(double seconds, char * out, size_t len) {
    if (seconds < 1.0) {
        snprintf(out, len, "just now");
    } else if (seconds < 100.0) {
        snprintf(out, len, "%.0f s ago", seconds);
    } else {
        snprintf(out, len, "%.0f minutes ago", seconds / 60.0);
    }
}

static void draw_cost(tShEngine * e, const tShMonitor * m) {
    double   last = sh_engine_last_seconds(e), whole = sh_engine_whole_seconds(e, sh_engine_current(e)), slowest = 0.0;
    uint32_t late = atomic_load(&m->late);
    int      slow = 0;
    char     text[160];

    snprintf(text, sizeof(text), "%.1f%% of a block's time, at most %.0f%%", atomic_load(&m->load) * 100.0, atomic_load(&m->worst) * 100.0);
    fact(0, 0, "CPU", care_if(atomic_load(&m->load) > 0.8), text);

    if (late == 0u) {
        snprintf(text, sizeof(text), "None");
    } else {
        snprintf(text, sizeof(text), "%u, the last %.1f ms, %s program %d", late, atomic_load(&m->lateSeconds) * 1000.0,
                 atomic_load(&m->lateChanging) ? "changing from" : "in", atomic_load(&m->lateProgram) + 1);
    }
    fact(0, 1, "Late blocks", care_if(late > 0u), text);

    if (whole > 0.0) {
        snprintf(text, sizeof(text), "Program %d: in %.0f ms, sounding after %.0f ms", sh_engine_current(e) + 1, last * 1000.0, whole * 1000.0);
    } else {
        snprintf(text, sizeof(text), "None yet");
    }
    fact(0, 2, "Last change", (tRgb)RGB_WHITE, text);

    for (int i = 0; i < SH_PROGRAMS; i++) {
        if (sh_engine_whole_seconds(e, i) > slowest) {
            slowest = sh_engine_whole_seconds(e, i);
            slow    = i;
        }
    }

    if (slowest > 0.0) {
        snprintf(text, sizeof(text), "Program %d: sounding after %.0f ms", slow + 1, slowest * 1000.0);
    }
    fact(0, 3, "Slowest", (tRgb)RGB_WHITE, text);
    snprintf(text, sizeof(text), "%.0f ms, at most %.0f ms", atomic_load(&m->wait) * 1000.0, atomic_load(&m->waitWorst) * 1000.0);
    fact(0, 4, "Kept waiting", care_if(atomic_load(&m->waitWorst) > 0.25), (slowest > 0.0) ? text : "None yet");
    snprintf(text, sizeof(text), "%u samples", sh_engine_latency(e));
    fact(0, 5, "Latency", (tRgb)RGB_WHITE, text);
}

static void draw_host(tShEngine * e, const tShMonitor * m) {
    static char   app[80];
    static double megabytes, readAt;    // of the whole host, so one for every open panel
    tShHostNow    host  = sh_engine_host_now(e);
    int           asked = atomic_load(&m->asked);
    char          text[160], when[32];

    if (app[0] == '\0') {
        sh_app_name(app, sizeof(app));
    }

    if ((sh_now() - readAt) > 1.0) {
        megabytes = sh_megabytes();
        readAt    = sh_now();
    }
    fact(1, 0, "Host", (tRgb)RGB_WHITE, app);

    if (host.running) {
        snprintf(text, sizeof(text), "%.0f Hz, blocks of %u, up to %u", host.rate, atomic_load(&m->frames), host.maxBlock);
    } else {
        snprintf(text, sizeof(text), "%.0f Hz, blocks of up to %u", host.rate, host.maxBlock);
    }
    fact(1, 1, "Audio", (tRgb)RGB_WHITE, text);

    if (!host.running) {
        snprintf(text, sizeof(text), "Not running this copy");
    } else {
        snprintf(text, sizeof(text), "%s, %.2f BPM", host.offline ? "Exporting" : (atomic_load(&m->playing) ? "Playing" : "Stopped"), atomic_load(&m->tempo));
    }
    fact(1, 2, "Now", (tRgb)RGB_WHITE, text);

    if (asked < 0) {
        snprintf(text, sizeof(text), "None yet from the host");
    } else {
        ago(sh_now() - atomic_load(&m->askedAt), when, sizeof(when));
        snprintf(text, sizeof(text), "%d%s, %s%s", asked + 1, atomic_load(&m->askedByDial) ? " by Program Select" : "", when, sh_engine_used(e, asked) ? "" : ": empty");
    }
    fact(1, 3, "Program change", care_if((asked >= 0) && !sh_engine_used(e, asked)), text);
    snprintf(text, sizeof(text), (megabytes < 1000.0) ? "%.0f MB" : "%.1f GB", (megabytes < 1000.0) ? megabytes : (megabytes / 1024.0));
    fact(1, 4, "Host's memory", (tRgb)RGB_WHITE, text);
}

static void draw_monitor(tShEngine * e) {
    double half = (CANVAS_W - (2.0 * MARGIN)) / 2.0;

    set_rgb_colour((tRgb)RGB_GREY_2);
    render_rectangle(mainArea, (tRectangle){{MARGIN, GRID_TOP}, {CANVAS_W - (2.0 * MARGIN), GRID_H}});
    say(MARGIN + 10.0, GRID_TOP + 7.0, 12.0, COLOUR_NOW, "THIS COPY AND ITS PLUG-IN");
    say(MARGIN + 10.0 + half, GRID_TOP + 7.0, 12.0, COLOUR_USED, "THE HOST");
    draw_cost(e, sh_engine_monitor(e));
    draw_host(e, sh_engine_monitor(e));
}

static const char * tab_name(int page, char * out, size_t len) {
    if (page >= PAGES) {
        return (page == LOG_PAGE) ? "Log" : "Monitor";
    }
    snprintf(out, len, "%d-%d", (page * PER_PAGE) + 1, (page + 1) * PER_PAGE);
    return out;
}

static void panel_top(void * user) {
    tShEngine * e = sh_plugin_engine(user);
    char        text[24];

    sh_main_hold();    // what is hosted may be on its way out: shPlatform notes §6
    draw_strip(e, sh_plugin_settle(user));

    for (int page = 0; page <= MONITOR_PAGE; page++) {
        bool holds = (page < PAGES) && ((sh_engine_current(e) / PER_PAGE) == page);

        button(tab_rect(page), tab_name(page, text, sizeof(text)),
               (page == gPage) ? (tRgb)RGB_GREY_7 : (holds ? synthlib_button_off_colour(COLOUR_NOW) : (tRgb)RGB_GREY_3),
               (page == gPage) ? (tRgb)RGB_BLACK : (tRgb)RGB_WHITE);
        tooltip_at(tab_rect(page), (page < PAGES) ? "Programs\nThe 128 programs, 32 to a page. The tab with the one now playing is tinted." :
                   ((page == LOG_PAGE) ? "Log\nWhat this copy did and when: changes, how long each took, and late blocks." :
                    "Monitor\nThe CPU it uses, late blocks, how long changes wait, and what the host is doing."));
    }

    if (gPage == LOG_PAGE) {
        bool on = atomic_load(&sh_engine_log(e)->on);

        button(log_button(1), on ? "ON" : "OFF", on ? COLOUR_NOW : synthlib_button_off_colour(COLOUR_NOW), on ? (tRgb)RGB_BLACK : (tRgb)RGB_WHITE);
        button(log_button(0), "Clear", (tRgb)RGB_GREY_5, (tRgb)RGB_BLACK);
        draw_log(e);
        tooltip_at(log_button(1), "Keep the log\nOn, this copy writes down what it does. Off, nothing new is added.");
        tooltip_at(log_button(0), "Clear\nEmpties the log.");
    } else if (gPage == MONITOR_PAGE) {
        button(log_button(0), "Clear", (tRgb)RGB_GREY_5, (tRgb)RGB_BLACK);
        draw_monitor(e);
        tooltip_at(log_button(0), "Clear\nSets the late blocks and the highest values back to nothing.");
    } else {
        draw_programs(e);
    }
    sh_main_release();
}

// ---- Pressed ----------------------------------------------------------------------------------------------------

static bool panel_press(void * user, tCoord at) {
    tShEngine * e = sh_plugin_engine(user);

    if (gNaming >= 0) {
        if (synthlib_name_field_press(&gName, at, sh_engine_name(e, gNaming))) {
            return true;
        }
    }

    if (inside(strip_button(0), at)) {
        sh_at_once(store, user, sh_engine_current(e));
        return true;
    }

    if (inside(strip_button(1), at)) {
        sh_later(show_window, user, sh_engine_window_open(e) ? 0 : 1);
        return true;
    }

    if (inside(strip_button(2), at) && !sh_can_choose()) {
        show_alert("Choose Plug-in", "Choosing a plug-in needs a program that shows a file window: install zenity or kdialog.");
        return true;
    }

    if (inside(strip_button(2), at)) {
        sh_later(choose_plugin, user, 0);
        return true;
    }

    for (int page = 0; page <= MONITOR_PAGE; page++) {
        if (inside(tab_rect(page), at)) {
            gPage = page;
            gBack = 0u;
            return true;
        }
    }

    if ((gPage == LOG_PAGE) && inside(log_button(1), at)) {
        atomic_store(&sh_engine_log(e)->on, !atomic_load(&sh_engine_log(e)->on));
        return true;
    }

    if ((gPage == LOG_PAGE) && inside(log_button(0), at)) {
        sh_log_clear(sh_engine_log(e));
        return true;
    }

    if ((gPage == MONITOR_PAGE) && inside(log_button(0), at)) {
        sh_monitor_clear(sh_engine_monitor(e));
        return true;
    }
    int program = cell_at(at);

    if (program < 0) {
        return false;
    }

    if (sh_engine_used(e, program) && inside(edit_rect(cell_rect(program % PER_PAGE)), at)) {
        bool shut = (program == sh_engine_current(e)) && sh_engine_window_open(e);

        sh_later(shut ? show_window : edit_program, user, shut ? 0 : program);
    } else if (sh_engine_used(e, program)) {
        go_to(user, program);
    } else {
        program_menu(user, program, at);
    }
    return true;
}

static bool panel_context(void * user, double x, double y) {
    int program = cell_at((tCoord){x, y});

    if (program >= 0) {
        program_menu(user, program, (tCoord){x, y});
    }
    return program >= 0;
}

static bool panel_key(void * user, int glfwKey, unsigned int codepoint) {
    (void)user;
    bool took = (gNaming >= 0) && synthlib_name_field_key(&gName, glfwKey, codepoint);

    if (!gName.active) {
        gNaming = -1;
    }
    return took;
}

static void panel_scroll(void * user, double x, double y, double dy) {
    if ((gPage == LOG_PAGE) && !synthlib_panel_ui_menu_active() && (y >= GRID_TOP) && (y < (GRID_TOP + GRID_H))) {
        static double carried;

        carried -= dy / LOG_ROW_H;
        int           rows = (int)carried;

        carried -= rows;
        gBack    = ((int)gBack + rows > 0) ? (uint32_t)((int)gBack + rows) : 0u;
        return;
    }
    synthlib_panel_ui_scroll(user, x, y, dy);
}

// ---- The settings below -----------------------------------------------------------------------------------------

static const char *           kOnOffName[]      = {"OFF", "ON"};
static const char *           kLengthName[]     = {"TIME", "1/32", "1/16", "1/8", "1/4", "1/2", "BAR"};
static const char *           kReturnName[]     = {"NOW", "BEAT", "BAR", "NEW"};

#define DIAL(id, label, steps, low, by)    {id, label, eSynthLibControlDial, steps, low, by, NULL, NULL, {0, 0, 0}}
#define SWITCH(id, label)                  {id, label, eSynthLibControlToggle, 1, 0.0, 1.0, NULL, kOnOffName, {0, 0, 0}}
#define COUNT(a)                           ((uint32_t)(sizeof(a) / sizeof((a)[0])))

static const tSynthLibControl kSwitchControls[] = {
    SWITCH(kFade,    "Fade"),
    DIAL(kFadeLevel, "Level",                       120, FADE_OFF_DB,  0.5),
    DIAL(kFadeTime,  "Time",                        100,         0.0,  5.0),
    {kDown,          "Down",    eSynthLibControlChoice,            6,   0.0, 1.0, NULL, kLengthName, {0, 0, 0}},
    {kUp,            "Up",      eSynthLibControlChoice,            6,   0.0, 1.0, NULL, kLengthName, {0, 0, 0}},
    DIAL(kSettle,    "Settle",                      200,         0.0, 10.0),
    SWITCH(kWarm,    "Warm-up"),
    DIAL(kWarmNote,  "Note",                        127,         0.0,  1.0),
    SWITCH(kPause,   "Pause"),
    {kReturn,        "Return",  eSynthLibControlChoice,            3,   0.0, 1.0, NULL, kReturnName, {0, 0, 0}},
};
static const tSynthLibControl kTableControls[]  = {
    SWITCH(kKeepEdits, "Keep"),
};
static const tSynthLibControl kOutputControls[] = {
    DIAL(kOutput, "Output", 72, -24.0, 0.5),
};
static const tSynthLibSection kSections[]       = {
    {"SWITCHING", {0.45, 0.72, 0.90}, kSwitchControls, COUNT(kSwitchControls), false, {0, 0, 0}, NULL},
    {"EDITS",     {0.92, 0.58, 0.35}, kTableControls,  COUNT(kTableControls),  false, {0, 0, 0}, NULL},
    {"OUTPUT",    RGB_SECTION_OUTPUT, kOutputControls, COUNT(kOutputControls), false,{   0,    0,    0}, NULL},
};
static const tSynthLibPage    kPage             = {"", kSections, COUNT(kSections)};

bool sh_panel_value_name(uint32_t id, double normalized, char * out, size_t len) {
    return synthlib_panel_value_name(&kPage, 1, id, normalized, out, len);
}

static bool panel_units(uint32_t id, const double * values, char * out, size_t len) {
    return sh_dial_text(id, values[id], out, len);
}

static bool panel_lit(void * user, uint32_t id, const double * values) {
    (void)user;

    switch (id) {
        case kFadeLevel:
            return (values[kFade] >= 0.5) && (values[kWarm] < 0.5);    // a warm-up note is never heard

        case kFadeTime:
            return ((values[kFade] >= 0.5) || (values[kWarm] >= 0.5)) && ((values[kDown] < 0.05) || (values[kUp] < 0.05));

        case kDown:
        case kUp:
            return (values[kFade] >= 0.5) || (values[kWarm] >= 0.5);

        case kWarmNote:
            return values[kWarm] >= 0.5;

        default:
            return true;
    }
}

// ---- Help -------------------------------------------------------------------------------------------------------

static void action_start(int index) {
    (void)index;
    show_alert("Getting Started",
               "Choose Plug-in picks the VST3 to host, and Show Plug-in opens its own window. Set a sound in it, then click an empty program to "
               "store it there. Do the same for each sound.\n\n"
               "A program change from the host, or a click here, puts that sound in. In Ableton Live, set the clip's Pgm to the "
               "number shown here. It works whether or not the plug-in follows program changes itself.\n\n"
               "The small window at the right of a program goes to it and shows the plug-in there: what you change there is kept in that program when you "
               "close it.\n\nRight-click a program to store over it, name it or clear it. Everything is saved in the host's project.\n\n"
               "One copy plays one sound at a time: sounds heard together need a copy each. SwapHost FX does the same for an effect.");
}

static void action_switching(int index) {
    (void)index;
    show_alert("Switching",
               "Fade takes the sound down to Level before the change and back after it. Notes still held are played again in the new "
               "sound.\n\n"
               "Settle waits for samples still loading: raise it if the first notes sound thin. Warm-up plays Note, unheard, while it "
               "settles, for a plug-in that only loads what is played.\n\n"
               "Down and Up are how long each fade lasts: Time, or a note length at the host's tempo. A long Down holds up the "
               "change itself; a long Up brings the new sound in gently.\n\n"
               "Return says when they do: Now suits a plug-in that follows the host's position, as a pattern player does. Beat and Bar wait "
               "in silence for the next one, and New leaves held notes out until the next is played.\n\n"
               "Pause stops the plug-in while it changes: only for one that clicks or crashes without it.");
}

static void action_log(int index) {
    (void)index;
    show_alert("The Log",
               "Turned on, the Log page lists what this copy does and when: program changes, how long each took, notes sent again, "
               "and any block that came late. Scroll for the older lines.");
}

static void action_monitor(int index) {
    (void)index;
    show_alert("The Monitor",
               "CPU is the part of each block's time that this copy and its plug-in take: near 100% the sound breaks up. Late blocks took longer than "
               "they last, and may have been heard as a click.\n\n"
               "Kept waiting is how long a change stood in line before it could begin: for the host, or for other copies changing at the same time.\n\n"
               "Program change is the last one the host sent. \"None yet\" while clips with program changes play means the host is not passing them on: "
               "check the track and its MIDI channel. A click in this window does not count.\n\n"
               "The memory is that of the whole host. Clear sets the late blocks and the highest values back to nothing.");
}

static void action_warnings(int index) {
    (void)index;
    show_alert("Times and Warnings",
               "The time beside a program is how long its last change took, until it sounded again.\n\n"
               "Orange words under the plug-in's name are a warning: it is known not to work here, it would not take a sound, it needs a longer "
               "Settle, or it is not installed. A missing plug-in's programs are kept.\n\n"
               "\"May be leaking\" means that the memory of the whole host kept growing over many changes. Often that is the plug-in, but something "
               "else in the project can cause it. Quitting the host and opening it again gives the memory back.");
}

static void action_about(int index) {
    (void)index;
    SYNTHLIB_APP_INIT();
    show_alert("About", synthlib_about_text("SwapHost"));
}

static void open_help_menu(tCoord anchor) {
    static tMenuItem items[7];

    items[0] = (tMenuItem){
        "Getting Started...", ITEM, action_start, 0, NULL, 0, 0.0, NULL
    };
    items[1] = (tMenuItem){
        "Switching...", ITEM, action_switching, 0, NULL, 0, 0.0, NULL
    };
    items[2] = (tMenuItem){
        "The Log...", ITEM, action_log, 0, NULL, 0, 0.0, NULL
    };
    items[3] = (tMenuItem){
        "The Monitor...", ITEM, action_monitor, 0, NULL, 0, 0.0, NULL
    };
    items[4] = (tMenuItem){
        "Times and Warnings...", ITEM, action_warnings, 0, NULL, 0, 0.0, NULL
    };
    items[5] = (tMenuItem){
        "About SwapHost...", ITEM, action_about, 0, NULL, 0, 0.0, NULL
    };
    items[6] = END_OF_MENU;
    open_context_menu(anchor, items, 0, 0.0);
}

static const tMenuBarItem     kMenuBar[] = {
    {"Controls", synthlib_panel_ui_open_controls_menu},
    {"Help",     open_help_menu                      },
    {NULL,       NULL                                },
};

// ---- The view ---------------------------------------------------------------------------------------------------

static const tSynthLibPanelUi gPanelUi   = {
    .product      = "SwapHost",
    .cards        = true,
    .canvasWidth  = CANVAS_W,
    .sectionsTop  = SECTIONS_TOP,
    .sections     = kSections,
    .sectionCount = COUNT(kSections),
    .paramCount   = kPanelCount,
    .menuBar      = kMenuBar,
    .help         = kShHelp,
    .helpCount    = COUNT(kShHelp),
    .hooks        = {.drawBefore = panel_top, .press = panel_press, .key = panel_key, .units = panel_units, .lit = panel_lit},
};

static void panel_init(void) {
    synthlib_panel_ui_init(&gPanelUi, sh_font_path());
    gName.maxLength = SH_NAME_MAX - 1;
    gName.commit    = name_done;

    for (uint32_t id = 0; id < kPanelCount; id++) {
        synthlib_panel_ui_set_default(id, sh_param_default(id));
    }
}

static const tSynthLibPanel   gPanel = {
    .canvasWidth  = CANVAS_W,
    .init         = panel_init,
    .sync         = synthlib_panel_ui_sync,
    .frame        = synthlib_panel_ui_frame,
    .press        = synthlib_panel_ui_press,
    .dragBy       = synthlib_panel_ui_drag_by,
    .keepsPointer = synthlib_panel_ui_keeps_pointer,
    .dragTo       = synthlib_panel_ui_drag_to,
    .release      = synthlib_panel_ui_release,
    .scroll       = panel_scroll,
    .key          = synthlib_panel_ui_key,
    .pointer      = synthlib_panel_ui_pointer,
    .menuActive   = synthlib_panel_ui_menu_active,
    .contextPress = panel_context,
};

void * sh_panel_create_view(const tSynthLibPluginDesc * desc, void * inst, double width, double height) {
    (void)desc;
    synthlib_undo_attach(inst, NULL, NULL);    // notes §2: dials only
    return synthlib_panel_view_create(&gPanel, inst, width, height);
}
