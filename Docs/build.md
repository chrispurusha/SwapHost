# Building SwapHost

`./do-plugin` builds and installs both formats, on [SynthLib](https://github.com/chrispurusha/SynthLib) beside this checkout and the VST3 SDK at
`~/Documents/vst3sdk` or `$VST3_SDK`. The host needs the SDK's headers, so the Audio Unit does too. `tools/do-test` checks the
switch and the table; `tools/do-test host <plug-in.vst3> <out folder> <states...>` runs the built VST3 with a plug-in inside.

`tools/do-windows-plugin` builds the Windows VST3 on a Mac, with llvm-mingw. `./do-release beta` makes the `.dmg`, the Windows `.zip` and
the Linux `.tar.gz` (`SWAPHOST_RELEASE_SKIP_LINUX=1` leaves the last out; it is built with zig).
