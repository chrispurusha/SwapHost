# SwapHost

![SwapHost with Sn2Alike inside: twelve programs, and the plug-in's own window behind](Docs/SwapHost-promo.png)

One plug-in, a new sound with every MIDI program change, even if the plug-in doesn't support program changes itself. A VST3 for macOS, Windows and (experimentally) Linux, and an Audio Unit
for macOS, that hosts one other VST3 plug-in, so a set needs one copy of a large instrument instead of one for each sound.

**The easiest way to install it is with [ChrisPurushaInstaller](https://github.com/chrispurusha/ChrisPurushaInstaller)**, which also keeps it up to date and can remove it.
Or download it from the [releases page](https://github.com/chrispurusha/SwapHost/releases) and follow the "Read Me First.txt" inside:

| | |
|---|---|
| Mac | `.dmg`: macOS 12 or later, Apple silicon or Intel. VST3 and Audio Unit |
| Windows | `-windows.zip`: Windows 10 or 11. `x64` for an ordinary PC, `arm64` for Windows on ARM. VST3 |
| Linux | `-linux.tar.gz`: glibc 2.31 or later (Ubuntu 20.04, Debian 11), X11 or XWayland. Intel and ARM. VST3 |

It is free and open source. Donations are gratefully received: see [Support](#support).

## What it does

**SwapHost** is the instrument, **SwapHost FX** the effect; both come in the one plug-in file.

With Kontakt 8 and Session Percussionist, 14 copies took about 12 GB; one copy switching between the same sounds takes under
2 GB, and a new sound is playing about half a second after its program change. The measurements are in
[Docs/design.md](Docs/design.md).

- **Choose Plug-in** picks what to host, **Show Plug-in** opens its own window. Click an empty program to store the sound as it stands.
- A program change, or a click, puts a program in. Notes still held are played again in the new sound.
- The small window beside a program goes to that program and shows the plug-in there, to edit it.
- Fades in ms or in note lengths at the host's tempo; held notes back at once, on the next beat or on the next bar.
- Settle, an optional unheard warm-up note, and a log of what it did and when.
- A Monitor page: the CPU it uses, late blocks and the program they came in, how long changes wait, and what the host is doing, down to the last program change it sent.
- The programs are saved in the host's project.
- A list of plug-ins known not to work, to need a longer Settle or to leak memory, with a warning in the window, and one for any that refuses a sound.
- A plug-in that has moved is found by its name. If it is missing, the programs are kept, and an effect lets the sound by.

One copy plays one sound at a time: sounds heard together need a copy each.

## Using it

1. Put SwapHost on a MIDI track, press **Choose Plug-in**, then **Show Plug-in**.
2. Set a sound in the plug-in and click an empty program to store it there. Do the same for each sound.
3. Send a program change with the number shown. In Ableton Live that is **Pgm** in a clip's settings.

On Linux, Choose Plug-in needs zenity or kdialog, and it hosts Linux VST3s only.

### Converting a Live set

New too, and tried on one large set only: listen to what it makes before you rely on it.

It is a script in this repository, not in the downloads, and for the Mac only: download or clone the whole of it.

`tools/convertset.py <set.als>` writes a new set, never changing the one it reads, with many copies of an instrument made into a few SwapHosts: a program per
track, program changes and differing levels, sends and effects in each clip, and a report of what was merged and what was left and why. `--list` shows it
without writing; `--only NAME` and `--skip NAME` choose plug-ins, tracks or groups. Kicks and basses stay on
their own tracks unless asked for (`--no-instant`), and `--instant WORD` keeps others. Python 3 as it comes with Xcode's tools.
[Its notes](Docs/code-notes/convertset.md).

## State of it

**It is a beta**: see the release's known issues. It hosts VST3 plug-ins only, by their main stereo output, and a host cannot automate the hosted plug-in's own parameters. A
change is a short gap, not seamless. Tried in Ableton Live 12 and Cubase 15 on a Mac. The Windows version is new: tried on Windows 11 with a test host, not in a DAW yet. The Linux version is newer still: tried in REAPER on ARM, with my own plug-ins inside.

## Building

See [Docs/build.md](Docs/build.md). It is built on a Mac, with [SynthLib](https://github.com/chrispurusha/SynthLib) checked out beside this folder, and the VST3 SDK, which the Audio Unit needs too.

## Support

If this is useful to you, you can [buy me a coffee](https://www.buymeacoffee.com/chrispurusha).

## Licence

GPL v3: [LICENSE](LICENSE), with what is linked in listed in [THIRD_PARTY.md](THIRD_PARTY.md). No other plug-in comes with it: what you host needs its own licence.

## Trademarks

VST is a trademark of Steinberg Media Technologies GmbH. The other plug-ins and programs named here are trademarks of their owners, who have nothing to do with this project.

## Working with LLMs

Development uses LLM assistance as a tool for research, coding, debugging and experimentation.
