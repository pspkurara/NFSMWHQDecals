# Vanilla decal normal-pass compatibility study

The lowest graphics path uses a matched vs_1_1/ps_1_1 pair. A decal cannot read the normal prepass directly via the stock low-profile shader.
For that verified pair only, use the authored shader adapter when the normal target and compatible shader profiles are available; leave the original
draw path in place when that evidence is missing. The adapter reads the body normal behind the decal rather than inventing a second decal surface.

Build a Win32 Release module. Verify on an isolated game copy at the stock low shader setting with the same car and camera: compare seams, specular
and environment lighting over the decal with the plugin off/on, then change display mode and re-enter the garage. Confirm that an incompatible
shader pair takes the stock draw path. The source and synthetic build do not establish in-game visual equivalence.
