A widescreen / high-resolution / feature mod for Comanche 4 (NovaLogic, 2001).

Display & Rendering
Borderless windowed mode at native desktop resolution, replacing the game's fixed 4:3 rendering.
HD HUD – redraws HUD panels at high resolution instead of the original low-res bitmaps, with panel layout kept centered/4:3-correct rather than stretched to the screen edges.
HD MFD – higher-resolution cockpit MFD/camera-screen textures and gauges, independently toggleable from the main HUD setting.
HD Water Reflections – improved-resolution water reflection rendering.
HD Main Menu Fonts – redrawn menu font (Serpentine), with an Arial Bold fallback for punctuation/symbols the font itself doesn't include.
Mission-entry loading screen and the post-mission "reloading" screen both corrected to 4:3 with black-bar letterboxing instead of being stretched to 16:9/21:9.
Bigger, scalable minimap icons, unified in size between the cockpit MFD and the third-person HUD map (0.5x / 0.75x / 1x / 1.25x).
Gameplay / Bug Fixes
FLIR Model Fix (toggle) – fixes a long-standing engine bug where the target camera/FLIR view always shows an object's "destroyed" model regardless of its real damage state. Switchable from the Mod menu and the pause menu.
Grass-rendering crash fix – patches a stack-overflow bug in the grass-patch uploader that could crash the game at higher grass settings; kept as a permanent background fix.
Fixed keybinding categories in the Bindings menu (previously miscategorized/ungrouped).
Fixed missing Key/Stick bind boxes for Cockpit FOV entries in the Bindings menu.
Fixed a misaligned "recent messages" text box (the one shown when pressing R).
Fixed a stretched/misaligned joystick-device-name button on the Controls > Joystick screen.
Fixed a delay/lockout bug on main-menu button clicks (now a configurable click-lock duration).
Reset-to-default now correctly restores all keybindings, including mod-added ones.
New Options & Controls
Cockpit FOV adjustment, with dedicated keybinds (default Numpad +/-) and joystick-button binding support.
Mouse sensitivity slider for flight control.
Paperdoll selection (1/2) – choose between two different damage/helicopter art sets.
Map icon size scaling (0.5x–1.25x), unified across MFD and HUD.
Pause menu reordered to Resume, Restart, Options, Quit.
Live preview while paused – changing Haze or View Distance in the pause menu shows the effect immediately without unpausing.
"Flight Stick" option renamed to "Joystick" for clarity.
Credits updated to include "Mod by PR3DAT0R".
Removed
Grass Draw Distance option (removed after testing showed the engine caps grass density regardless of setting; the underlying crash-guard was kept).
Art
Custom/upscaled HUD, MFD, weapon-lock, and FARP textures, plus an additional paperdoll (damage-model) art set.
Install
Copy C4Widescreen.asi, C4Widescreen.ini and the art folder folder into your Comanche 4 install directory, alongside a renamed Ultimate ASI Loader (dsound.dll).

Security note
This mod ships only as an .asi plugin plus data files — it never includes or redistributes a modified copy of the game's own executable.
