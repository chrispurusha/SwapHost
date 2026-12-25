/*
 * SwapHost - plug-ins known to need care.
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

// Notes: Docs/code-notes/shKnown.md - "// notes §k" refers there.

#include <string.h>

#include "shKnown.h"

#define EDITOR    "it controls a hardware instrument"
#define LONG      "it goes on changing after it says it has finished"
#define SILENT    "it made no sound in the test"
#define HOST      "it was left out of the test"

// tools/convertset.py reads these rows too: one to a line, as they are. notes §2
static const tShKnown kKnown[] = {
    {"LegacyCell",          eShKnownNo,         0, "it does not take its own saved sound back"                },
    {"Access Virus Editor", eShKnownNo,         0, EDITOR                                                     },
    {"Analog Four",         eShKnownNo,         0, EDITOR                                                     },
    {"Analog Keys",         eShKnownNo,         0, EDITOR                                                     },
    {"Analog Rytm",         eShKnownNo,         0, EDITOR                                                     },
    {"Ctrl-E",              eShKnownNo,         0, EDITOR                                                     },
    {"Minitaur Editor",     eShKnownNo,         0, EDITOR                                                     },
    {"Minitaur Editor-VI",  eShKnownNo,         0, EDITOR                                                     },
    {"Gearmulator MM",      eShKnownSlow,    2000, LONG                                                       },
    {"GoldfingerFX",        eShKnownSlow,    1500, LONG                                                       },
    {"Goldfinger",          eShKnownSlow,    1000, LONG                                                       },
    {"JadeFX",              eShKnownSlow,    1000, LONG                                                       },
    {"Vavra",               eShKnownSlow,     500, LONG                                                       },
    {"Gearmulator MD",      eShKnownKeeps,      5, "it was also silent in the test"                           },
    {"OB-1",                eShKnownKeeps,      2, "it can crash if changed while it sounds, so leave Fade on"},
    {"BFDPlayer",           eShKnownKeeps,      1, ""                                                         },
    {"Padshop",             eShKnownKeeps,      1, ""                                                         },
    {"Splice INSTRUMENT",   eShKnownKeeps,      1, ""                                                         },
    {"BFD3",                eShKnownUntried,    0, SILENT                                                     },
    {"FabFilter Micro",     eShKnownUntried,    0, SILENT                                                     },
    {"FabFilter One",       eShKnownUntried,    0, SILENT                                                     },
    {"FabFilter Pro-DS",    eShKnownUntried,    0, SILENT                                                     },
    {"FabFilter Pro-G",     eShKnownUntried,    0, SILENT                                                     },
    {"FabFilter Simplon",   eShKnownUntried,    0, SILENT                                                     },
    {"FabFilter Twin 3",    eShKnownUntried,    0, SILENT                                                     },
    {"Kontakt 7",           eShKnownUntried,    0, SILENT                                                     },
    {"Massive X",           eShKnownUntried,    0, SILENT                                                     },
    {"Omnisphere",          eShKnownUntried,    0, SILENT                                                     },
    {"PPG Wave 3.V",        eShKnownUntried,    0, SILENT                                                     },
    {"Reaktor 6",           eShKnownUntried,    0, SILENT                                                     },
    {"Trilian",             eShKnownUntried,    0, SILENT                                                     },
    {"Komplete Kontrol",    eShKnownUntried,    0, HOST                                                       },
    {"Maschine 2",          eShKnownUntried,    0, HOST                                                       },
    {"Melodyne",            eShKnownUntried,    0, HOST                                                       },
    {"MPC 3",               eShKnownUntried,    0, HOST                                                       },
    {"WaveLab",             eShKnownUntried,    0, HOST                                                       },
};

const tShKnown * sh_known(const char * bundle) {
    const char * name = strrchr(bundle, '/');

    name = (name != NULL) ? (name + 1) : bundle;
    const char * end  = strstr(name, ".vst3");
    size_t       len  = (end != NULL) ? (size_t)(end - name) : strlen(name);

    for (size_t i = 0; i < (sizeof(kKnown) / sizeof(kKnown[0])); i++) {
        if ((strlen(kKnown[i].name) == len) && (memcmp(kKnown[i].name, name, len) == 0)) {
            return &kKnown[i];
        }
    }

    return NULL;
}
