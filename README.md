# SwapHost

A VST3 and Audio Unit for macOS that hosts one other VST3 plug-in and changes its whole sound on a program change,
so a set needs one copy of a large instrument instead of one for each sound.

With Kontakt 8 and Session Percussionist, 14 copies took about 12 GB; one copy switching between the same sounds takes under
2 GB, and a new sound is playing about half a second after its program change. The measurements are in
[Docs/design.md](Docs/design.md).

- **Choose Plug-in** picks what to host, **Open Window** shows it. Click an empty program to store the sound as it stands.
- A program change, or a click, puts a program in. Notes still held are played again in the new sound.
- The small window beside a program opens the hosted plug-in on that program, to edit it.
- Fades in ms or in note lengths at the host's tempo; held notes back at once, on the next beat or on the next bar.
- Fade, Settle, an optional unheard warm-up note, and a log of what it did and when.
- The programs are saved in the host's project.
- A list of plug-ins known not to work, to need a longer Settle or to leak memory, with a warning in the window, and one for any that refuses a sound.
- A plug-in that has moved is found by its name. If it is missing, the programs are kept, and an effect lets the sound by.

One copy plays one sound at a time: sounds heard together need a copy each.

**It is new, and there is no release yet**: build it as below. SwapHost is a working name. It hosts VST3 plug-ins only, by their main stereo output, and a host cannot automate the
hosted plug-in's own parameters. A change is a short gap, not seamless. Tried in Ableton Live 12.

## Converting a Live set

New too, and tried on one large set only: listen to what it makes before you rely on it.

`tools/convertset.py <set.als>` writes a new set, never changing the one it reads, with many copies of an instrument made into a few SwapHosts: a program per
track, program changes and differing levels, sends and effects in each clip, and a report of what was merged and what was left and why. `--list` shows it
without writing; `--only NAME` and `--skip NAME` choose plug-ins, tracks or groups. Kicks and basses stay on
their own tracks unless asked for (`--no-instant`), and `--instant WORD` keeps others. Python 3 as it comes with Xcode's tools.
[Its notes](Docs/code-notes/convertset.md).

## Building

`./do-plugin` builds and installs both formats, on [SynthLib](../SynthLib) beside this checkout and the VST3 SDK at
`~/Documents/vst3sdk` or `$VST3_SDK`. The host needs the SDK's headers, so the Audio Unit does too. `tools/do-test` checks the
switch and the table; `tools/do-test host <plug-in.vst3> <out folder> <states...>` runs the built VST3 with a plug-in inside.

GPL v3: [LICENSE](LICENSE).
