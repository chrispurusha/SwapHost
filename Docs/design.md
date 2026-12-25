# SwapHost

Working name. Started 2026-12-25. A VST3 and Audio Unit that hosts one other plug-in, keeps a table of that plug-in's states,
and puts one of them in when a program change arrives - so a set needs one copy of a large instrument where it had one per
sound.

## 1. Why

Measured 2026-12-25 with Kontakt 8.15.2 and Session Percussionist, on a real Live set with 27 Kontakts, 14 of them in one
percussion group. Off line, on an M4 Max.

| | |
|---|---|
| 14 separate instances | about 12 GB (0.6 to 1.1 GB each, in two processes of seven) |
| One instance, switched between four of the same states | 1.3 to 1.6 GB, and not growing |
| `setState` on a running instance, 9 MB | 0.37 to 0.40 s on the main thread |
| Longest audio block while that ran | under 8 ms, of 10.7; no dropout |
| Notes sent as soon as `setState` returns | wrong: about half the level, layers missing, for as long as they are held |
| An idle instance | 1.1 to 1.5% of one core; one playing, about 32% |
| Notes sent 0.1 s later or more | the same as a fresh load, in every run |

In that set 87 scenes use one percussion Kontakt, 5 use two and 8 use three, so three copies of this do the work of 14.
**One copy plays one program at a time**: what sounds together needs a copy each.

## 2. A switch

1. A program change arrives on the audio thread. An empty program, or the one already in, does nothing.
2. The output fades to Fade Level, silence unless set higher. Fade can be switched off.
3. Every sounding note is released in the old sound.
4. The main thread gives the plug-in its new state. Its audio keeps running, unless Pause is on.
5. Settle: a wait, 150 ms at first, for samples still loading after `setState` returns. There is no way to ask a plug-in.
   Warm-up, off at first, plays one note through it, always unheard, for a plug-in that loads only what is played. Session
   Percussionist did not need it: 0.1 s and no note gave the sound of a fresh load. The note is chosen because some keys of
   a phrase instrument only change its pattern, and because a long tail would be heard after the fade.
6. Controllers seen so far, then the notes still held, are sent again. A phrase instrument is held for a bar at a time, and
   without this a note arriving with the program change would be silent for the bar.
7. The output fades back up.

A program change during a switch is taken after it, the newest only. Off line the render waits for the switch.

## 3. The table

128 programs, shown as 1 to 128, each a name and the plug-in's whole state (component and controller), in this plug-in's own
saved state, so the host's project holds everything. The states are opaque. They cost their own size in memory, 9 MB each for
Session Percussionist.

Keep Edits stores the current program when the plug-in's window closes, and before a switch with it open: the way separate
instances behave. Off, only Store writes.

If the hosted plug-in is missing, the table is kept and saved back unchanged.

## 4. What the host sees

An instrument and an effect from one bundle. The Program parameter is how VST3 hosts deliver program changes; the Audio Unit
wrapper turns the MIDI message into it. Controllers, pressure and bend go through hidden parameters to whatever the hosted
plug-in maps them to. The hosted plug-in's own latency is reported.

The built VST3 with Kontakt inside, four of the states as programs (`tools/do-test host`, 2026-12-25): every program at the
level of a fresh load from half a second on, longest block 8.8 ms of 10.7, 1.6 to 1.8 GB, saved and restored to the same
bytes.

The Program Select parameter does the same as a program change and can be automated, so a clip's envelope can carry it.

Fades last a time in ms, or a note length (1/32 to a bar) at the host's tempo. Held notes come back at once, on the next beat, on the next bar, or not at all
(Return): a phrase instrument follows the song position, so it comes back in step either way. The icon beside a program opens the hosted plug-in's window on it.

One large set in Ableton Live 12.4.17 (2026-12-25), kicks and basses left alone, 126 of its tracks in 23: ready in 45 to 48 s against 73 to 75, footprint 38 GB
against 67. Cold jumps between scenes: everything was in after 0.75 to 2.3 s, quick instruments after about 40 ms, the shortest changes first.

## 5. Limits now

- VST3 plug-ins only are hosted; the main stereo output only.
- The hosted plug-in's own parameters cannot be automated by the host.
- Its window is separate, not inside this one's.
- A short note that starts and ends within a switch is lost.

## 6. Next

1. **No gap: a second, waiting instance.** The next program is put into it ahead of time, and the old sound plays until it is
   ready. Two instances instead of one, still not fourteen.
2. **Knowing sooner in a set played in any order.** A small device in Live could see that a scene has been launched and is waiting for its bar, and ask for the
   program then: up to a bar's notice. With the waiting instance above, no gap at all.
3. A chain of plug-ins; the table then holds a state for each.
4. A set of automatable slots, each given one of the hosted plug-in's parameters.
5. Audio Units as hosted plug-ins; more outputs.
6. Windows: the host is plain VST3 apart from its window and bundle loading.
7. Kontakt's own memory settings: how much of each sample it preloads. Measure memory, change time and dropouts at several sizes, and say which
   suits one Kontakt that switches; less preloaded may also make each change quicker.

## 7. Before a release

- `installer.txt` in the top folder (`plugin|SwapHost|Instruments and effects|...`) and a `do-release`, so ChrisPurushaInstaller lists it; the installer's link near
  the top of the README and in the release notes.
- The name is a working one.
