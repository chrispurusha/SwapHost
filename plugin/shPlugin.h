/*
 * SwapHost - the parameters, and one copy as its panel sees it.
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

#ifndef SH_PLUGIN_H
#define SH_PLUGIN_H

#include "shEngine.h"
#include "synthlibPlugin.h"

// Ids are saved in projects and never change; new ones go at the end, before the controllers
enum {
    kFade = 0,
    kFadeLevel,
    kFadeTime,
    kSettle,
    kWarm,
    kWarmNote,
    kPause,
    kKeepEdits,
    kOutput,
    kProgram,
    kSelect,                               // the same, for a host to automate. shEngine notes §5
    kReturn,
    kDown,                                 // the fades' lengths: Time, or a part of a bar
    kUp,
    kPanelCount,
    kControl    = 1000,                    // + a controller: hidden, on to the hosted plug-in
    kParamCount = kPanelCount + SH_CONTROLS
};

#define FADE_OFF_DB    (-60.0)

tShEngine * sh_plugin_engine(void * inst);
double sh_plugin_settle(void * inst);    // seconds
bool sh_dial_text(uint32_t id, double normalized, char * out, size_t len);
void * sh_panel_create_view(const tSynthLibPluginDesc * desc, void * inst, double width, double height);
bool sh_panel_value_name(uint32_t id, double normalized, char * out, size_t len);
double sh_param_default(uint32_t id);

#define CANVAS_W    (800.0)
#define CANVAS_H    (424.0)

#endif
