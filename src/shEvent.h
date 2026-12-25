/*
 * SwapHost - a note or a control, on its way to the hosted plug-in.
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

#ifndef SH_EVENT_H
#define SH_EVENT_H

#include <stdint.h>

#define SH_CONTROLS    (130)       // 128 controllers, channel pressure, pitch bend

typedef enum {
    eShNoteOff = 0,
    eShNoteOn,
    eShPressure,    // one key's
    eShControl,     // key is the controller, 128 channel pressure, 129 bend; value 0 to 1
} tShEventKind;

typedef struct {
    tShEventKind kind;
    uint32_t     offset;
    uint8_t      channel;
    uint8_t      key;
    float        value;
} tShEvent;

#endif
