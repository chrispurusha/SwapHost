# shPanel

## 1. The pages
The programs in pages of 32, and the log and the monitor as pages beside them. The page, the log's place and the name being typed are one for
every open panel. File windows and the plug-in's window open after the press has ended, since both run loops of their own.

## 2. Undo covers the dials only
SynthLib's undo copies a plug-in's whole state at every press, and keeps two copies for each step that changed it. Here the
state is every program's sound - over 100 MB for a full Kontakt table - so the panel detaches it. Storing over a program or
clearing one is not undone by the Edit menu; the host's own undo and its saved project still hold the old one.

## 3. Tooltips (2027-01-01)

The words for the dials are `shHelp.h`, by section and label; SynthLib's shared panel shows them and has the switch in its Controls
menu. The pages, slots and buttons this file draws itself say theirs with `tooltip_at()` as they are drawn.
