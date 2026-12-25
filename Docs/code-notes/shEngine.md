# shEngine

## 1. The lock
Held by the audio thread for each block, by trying only: a block that cannot have it is silent. The main thread takes it to
exchange the plug-in, to restart it for another rate and, with Pause on, while a state goes in. Loading and the ordinary
`setState` happen without it, which is why sound goes on during them.

## 2. Going to a program
`target` is the newest program asked for. The same one again does nothing, even in the middle of the switch. A host hands a
parameter it was told of back to the plug-in: with the change reported to the host, that came back during Settle and began the
switch again, for ever (2026-12-25). So the host is not told either.

A 5 ms timer on the main queue does the main thread's part. If the host has run no block for a quarter of a second, the change is
made there and then.

## 3. Keep Edits
`touched` is set while the plug-in's window is open; plug-ins do not reliably say that something has changed. The current program
is stored when the window shuts, and before a switch with it open.

## 4. The host's save and restore
A host asks how long the state is, then for the bytes. A plug-in's own state may be another length each time, so the plug-in
shell keeps the first answer. With the hosted plug-in missing, what was loaded is written back as it came. A restore with the same
plug-in already here (the host's undo) only puts the state in.
