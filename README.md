# SwapHost

Working name. Private. A VST3 and Audio Unit that hosts one other VST3 plug-in and changes its whole sound on a program change,
so a set needs one copy of a large instrument instead of one for each sound.

With Kontakt 8 and Session Percussionist, 14 copies took about 12 GB; one copy switching between the same sounds takes under
2 GB, and a new sound is playing about half a second after its program change. The measurements are in
[Docs/design.md](Docs/design.md).

- **Choose Plug-in** picks what to host, **Open Window** shows it. Click an empty program to store the sound as it stands.
- A program change, or a click, puts a program in. Notes still held are played again in the new sound.
- Fade, Settle, an optional unheard warm-up note, and a log of what it did and when.
- The programs are saved in the host's project.

One copy plays one sound at a time: sounds heard together need a copy each.

## Building

`./do-plugin` builds and installs both formats, on [SynthLib](../SynthLib) beside this checkout and the VST3 SDK at
`~/Documents/vst3sdk` or `$VST3_SDK`. The host needs the SDK's headers, so the Audio Unit does too. `tools/do-test` checks the
switch and the table; `tools/do-test host <plug-in.vst3> <out folder> <states...>` runs the built VST3 with a plug-in inside.

GPL v3: [LICENSE](LICENSE).
