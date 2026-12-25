# shPlugin

An instrument and an effect from one bundle; the effect is `aumf`, an Audio Unit effect that takes MIDI, or no program change
would reach it. Controllers come through 130 hidden parameters, all on channel 1: a parameter has no channel.

## 2. Controllers at rest

A host that restores a project says where every parameter stands, the hidden ones too, and those were all at 0. Expression at 0 is silence, in any plug-in that
follows it: Roland's TB-303 did, Kontakt and Serum do not, so it was found late (2026-12-25). Each now rests where the MIDI recommendation puts it (volume 100,
expression 127, pan and balance 64, bend in the middle), and a value that only repeats that is not passed on until the controller has moved.
