# shHost

## 1. What it is
One VST3 plug-in, hosted: the first class of the kind wanted in its bundle. Bundles are never unloaded. The host objects are in
`shHostParts.h`, inside an unnamed namespace so that nothing in a hosted plug-in's image can be taken for them.

## 2. A state
The component's length in four bytes, the component's state, then the controller's own. Roland's plug-ins take the component
state on the controller first, or crash: their controllers have no parameters until then.

## 3. The window
A plain floating `NSPanel` with notification observers, not a class of our own: Objective-C class names are global to the
process, and the VST3 and the Audio Unit may both be loaded in one host. When it is shut by hand, `closed` is called from
inside the closing, and the engine takes the view away on its next tick.
