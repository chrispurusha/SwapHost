/*
 * SwapHost - what each control does, for its tooltips. Included by shPanel.c only.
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

#ifndef SH_HELP_H
#define SH_HELP_H

#include "controlHelp.h"

// *INDENT-OFF*
static const tSynthLibHelp kShHelp[] = {
    {"SWITCHING", "Fade", "Takes the sound down before a change and brings it back after. Off, the plug-in plays at full level up to the change, which may be heard as a click."},
    {"SWITCHING", "Level", "How far down the fade goes. Off is silence; higher leaves some of the sound in while it changes. A change with Warm-up on is always silent."},
    {"SWITCHING", "Time", "How long a fade lasts where Down or Up says TIME. Longer is smoother, and a longer fade down holds up the change."},
    {"SWITCHING", "Down", "How long the fade down lasts: TIME as set beside it, or a note length at the host's tempo. The change waits for it to end."},
    {"SWITCHING", "Up", "How long the new sound takes to come in: TIME as set beside it, or a note length at the host's tempo."},
    {"SWITCHING", "Settle", "How long it waits after a change for samples still loading. Raise it if the first notes sound thin; lower is quicker."},
    {"SWITCHING", "Warm-up", "Plays a note, unheard, while the new sound settles, for a plug-in that loads only what is played."},
    {"SWITCHING", "Note", "The note Warm-up plays. Pick one that the sounds use."},
    {"SWITCHING", "Pause", "Stops the plug-in while it takes the new sound. Only for one that clicks or crashes without it."},
    {"SWITCHING", "Return", "When held notes play again in the new sound: NOW, on the next BEAT or BAR, or not until a NEW note. NOW suits a plug-in that follows the host's position."},
    {"EDITS", "Keep", "What you change in the plug-in's window stays in the program you are on, stored when the window closes or the program changes. Off, only Store keeps it."},
    {"OUTPUT", "Output", "The level of everything that leaves this copy, whichever program is playing."},
};
// *INDENT-ON*

#endif // SH_HELP_H
