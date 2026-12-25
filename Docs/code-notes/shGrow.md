# shGrow

## 1. A plug-in that leaks
Some plug-ins keep a little memory at every change. Nothing here can free it, so the window warns. The computer counts memory for the whole host, not for one plug-in, so:

- It is read just before a state goes in, when the last program has long settled. Only changes to a program that has been in before count: the first time, a
  plug-in may rightly keep what it loaded.
- The lowest reading of each ten changes stands for them, since programs differ in size and many plug-ins free what they held late.
- It takes three stretches in a row, each 10 MB or more above the last, so a warning needs at least forty changes. One that does not rise ends it.

Other things in the host can still cause it: another plug-in that leaks, or a set being built meanwhile. So the words are "may be". With several instances the one that
leaks is not told from the rest; the measured list (shKnown notes §1) is what names one. Under 1 MB a change nothing is said: a long set makes a few hundred changes.
