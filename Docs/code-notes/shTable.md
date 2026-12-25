# shTable

## 1. The saved form
`SWH1`, then little-endian 32-bit lengths and numbers: the current program, the path, the live state, the count of programs, and
for each its number, name and state. `live` is there only when the plug-in stands differently from its current program: never
stored, or its window has been open. A table that does not read whole leaves the old one as it was.
