[README.md](https://github.com/user-attachments/files/36736053/README.md)
A widescreen / high-resolution / feature mod for Comanche 4 (NovaLogic, 2001).

Display & Rendering
Borderless windowed mode at native desktop resolution, replacing the game's fixed 4:3 rendering.
HD HUD – redraws HUD panels at high resolution instead of the original low-res bitmaps, with panel layout kept centered/4:3-correct rather than stretched to the screen edges.
HD MFD – higher-resolution cockpit MFD/camera-screen textures and gauges, independently toggleable from the main HUD setting.
HD Water Reflections – improved-resolution water reflections that reach as far as the View Distance.# C4Widescreen

A widescreen / high-resolution / feature mod for Comanche 4 (NovaLogic, 2001).

**Download:** get `C4Widescreen_v71b.zip` from the [Releases page](https://github.com/preds-01/Comanche-4-Widescreen-Fix/releases). What changed is in [CHANGELOG.md](CHANGELOG.md).

## Install

1. In Steam, right-click Comanche 4 and choose **Manage > Browse local files**.
2. Open `C4Widescreen_v71b.zip` and copy everything inside its `C4Widescreen` folder into the game folder, next to `c4.exe`.
3. Start the game and pick your monitor's resolution in the video options.

`dsound.dll` is [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) by ThirteenAG (MIT licence), included in the download.

**Updating?** Replace `C4Widescreen.asi` and the `art` folder, and keep your own `C4Widescreen.ini` to keep your settings.

## Display & Rendering

- Borderless windowed mode at native desktop resolution, replacing the game's fixed 4:3 rendering.
- **HD HUD** – redraws HUD panels at high resolution instead of the original low-res bitmaps, with panel layout kept centered/4:3-correct rather than stretched to the screen edges.
- **HD MFD** – higher-resolution cockpit MFD/camera-screen textures and gauges, independently toggleable from the main HUD setting.
- **HD Water Reflections** – improved-resolution water reflections that reach as far as the View Distance.
- **HD Main Menu Fonts** – menu text redrawn in high resolution, and the big menu titles made sharp from the game's own letters.
- Mission-entry loading screen and the post-mission "reloading" screen both corrected to 4:3 with black-bar letterboxing instead of being stretched to 16:9/21:9.
- HD menu mouse cursor, also from your own art\newarow1.png.
- Bigger, scalable minimap icons, unified in size between the cockpit MFD and the third-person HUD map (0.5x / 0.75x / 1x / 1.25x).

## Gameplay / Bug Fixes

- **FLIR Model Fix (toggle)** – fixes a long-standing engine bug where the target camera/FLIR view always shows an object's "destroyed" model regardless of its real damage state. Switchable from the Mod menu and the pause menu.
- **Grass-rendering crash fix** – patches a stack-overflow bug in the grass-patch uploader that could crash the game at higher grass settings; kept as a permanent background fix.
- Fixed keybinding categories in the Bindings menu (previously miscategorized/ungrouped).
- Fixed missing Key/Stick bind boxes for Cockpit FOV entries in the Bindings menu.
- Fixed the message review (R): its text now stays inside its box on widescreen.
- Fixed a stretched/misaligned joystick-device-name button on the Controls > Joystick screen.
- Fixed a delay/lockout bug on main-menu button clicks (now a configurable click-lock duration).
- Fixed Cockpit FOV, its keys, mouse sensitivity and map icon size resetting every time the game starts.
- Fixed terrain that could go missing at the screen edges with an FOV above 100%.
- Reset-to-default now correctly restores all keybindings, including mod-added ones.

## New Options & Controls

- Cockpit FOV adjustment, with dedicated keybinds (default Numpad +/-) and joystick-button binding support.
- Third Person FOV adjustment (70%–150%) for the outside views. The FOV keys change whichever view you are in.
- **Third Person Height** – raises or lowers the camera behind the helicopter (-3 m to +5 m, in half-metre steps).
- **Resolution and Aspect Ratio in the pause menu** – change them in the middle of a mission, without going back to the main menu.
- **Cockpit Cursor Limit** – lets the mouse cursor in the cockpit go all the way to the bottom of the screen, at any Cockpit FOV.
- **Centred HUD Text (toggle)** – HUD numbers and waypoint letters sit in the middle of their boxes and circles, and the ammo list in the middle of its panel.
- **Sharp cutscene captions** – the location text in the cutscenes is redrawn in high resolution (part of HD HUD).
- **Sharp cutscene fades** – no more blocky picture when one shot fades into the next.
- **Unlock All Missions (Single Player)** – opens every mission for the current pilot, after a Yes/No question. You'll find them under Mission Archives. Your pilot file is backed up first (c4plyr_backup.sav).
- **AI Stinger Tracking** – how fast enemy Stinger missiles can turn: 120°/s (the game's own), 60, 25 (the mod's default) or 10. Your own Stingers don't change.
- **Gamepad support** – throttle, rudder, pitch and roll work on any axis, and the triggers can be bound to weapons and other actions. Throttle Hold keeps the throttle where you leave it.
- **Xbox gamepad defaults** – right trigger fires, left trigger locks targets, the right stick flies (pitch and roll), the left stick climbs, descends and turns. The D-pad changes the view (up cockpit, right chase, left first person) and works the landing gear (down). Clicking the left stick opens the bay doors, clicking the right stick releases the EFAMs. Prefer flying with the left stick? Change "Fly with" in the pause menu under Options > Controls. Everything can be rebound or reset to default.
- **Menus on the gamepad** – Start pauses and unpauses. The main menus, the pause menu and the FARP screen all work with the D-pad, A and B.
- Controllers can be connected while the game is running. If yours drops out in a single player mission, the game pauses.
- **Intro and victory films work again** – the Steam version is missing the program that played them, so the mod plays the game's own files. No codecs or extra downloads.
- **Model Viewer (main menu)** – look at 229 of the game's models from every side: helicopters, aircraft, vehicles, ships, people, weapons, buildings and more, intact, damaged or destroyed.
- Update Game in the main menu is now Mod Updates and opens this page (the game's own update server is gone).
- **Map Height Colours (toggle)** – shows the cockpit map's green-to-red ground height colours on the HUD map in the outside views.
- Mouse sensitivity slider for flight control.
- **Paperdoll selection (1/2)** – choose between two different damage/helicopter art sets.
- Map icon size scaling (0.5x–1.25x), unified across MFD and HUD.
- Graphics settings at their maximum are marked (MAX in the pause menu, * in Options > Video).
- Pause menu reordered to Resume, Restart, Options, Quit.
- **Live preview while paused** – changing Haze or View Distance in the pause menu shows the effect immediately without unpausing.
- "Flight Stick" option renamed to "Joystick" for clarity.
- Credits updated to include "Mod by PR3DAT0R".

## Removed

- Grass Draw Distance option (removed after testing showed the engine caps grass density regardless of setting; the underlying crash-guard was kept).

## Art

- Custom HUD, MFD, weapon-lock, and FARP textures, plus an additional paperdoll (damage-model) art set.

## Building from source

See [BUILDING.md](BUILDING.md). Technical notes are in [docs/DETAILS.md](docs/DETAILS.md).

## Licence

- **Code:** GNU LGPL, version 2.1 or later ([LICENSE](LICENSE)). If you share a changed version, share its source too.
- **Film decoder** (`src/bink.h`): derived from [FFmpeg](https://ffmpeg.org), also LGPL 2.1 or later.
- **Art:** drawn by PR3DAT0R, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/): free to use and change, with credit.

Details are in [NOTICE.md](NOTICE.md).

## Security note

This mod ships only as an .asi plugin plus data files — it never includes or redistributes a modified copy of the game's own executable.

This is an unofficial fan project. It isn't affiliated with or endorsed by NovaLogic or the game's current rights holders. You need your own copy of the game.

HD Main Menu Fonts – menu text redrawn in high resolution, and the big menu titles made sharp from the game's own letters.
Mission-entry loading screen and the post-mission "reloading" screen both corrected to 4:3 with black-bar letterboxing instead of being stretched to 16:9/21:9.
HD menu mouse cursor, also from your own art\newarow1.png.
Bigger, scalable minimap icons, unified in size between the cockpit MFD and the third-person HUD map (0.5x / 0.75x / 1x / 1.25x).
Gameplay / Bug Fixes
FLIR Model Fix (toggle) – fixes a long-standing engine bug where the target camera/FLIR view always shows an object's "destroyed" model regardless of its real damage state. Switchable from the Mod menu and the pause menu.
Grass-rendering crash fix – patches a stack-overflow bug in the grass-patch uploader that could crash the game at higher grass settings; kept as a permanent background fix.
Fixed keybinding categories in the Bindings menu (previously miscategorized/ungrouped).
Fixed missing Key/Stick bind boxes for Cockpit FOV entries in the Bindings menu.
Fixed the message review (R): its text now stays inside its box on widescreen.
Fixed a stretched/misaligned joystick-device-name button on the Controls > Joystick screen.
Fixed a delay/lockout bug on main-menu button clicks (now a configurable click-lock duration).
Fixed Cockpit FOV, its keys, mouse sensitivity and map icon size resetting every time the game starts.
Fixed terrain that could go missing at the screen edges with an FOV above 100%.
Reset-to-default now correctly restores all keybindings, including mod-added ones.
New Options & Controls
Cockpit FOV adjustment, with dedicated keybinds (default Numpad +/-) and joystick-button binding support.
Third Person FOV adjustment (70%–150%) for the outside views. The FOV keys change whichever view you are in.
Third Person Height – raises or lowers the camera behind the helicopter (-3 m to +5 m, in half-metre steps).
Resolution and Aspect Ratio in the pause menu – change them in the middle of a mission, without going back to the main menu.
Cockpit Cursor Limit – lets the mouse cursor in the cockpit go all the way to the bottom of the screen, at any Cockpit FOV.
Centred HUD Text (toggle) – HUD numbers and waypoint letters sit in the middle of their boxes and circles, and the ammo list in the middle of its panel.
Sharp cutscene captions – the location text in the cutscenes is redrawn in high resolution (part of HD HUD).
Sharp cutscene fades – no more blocky picture when one shot fades into the next.
Unlock All Missions (Single Player) – opens every mission for the current pilot, after a Yes/No question. You'll find them under Mission Archives. Your pilot file is backed up first (c4plyr_backup.sav).
AI Stinger Tracking – how fast enemy Stinger missiles can turn: 120°/s (the game's own), 60, 25 (the mod's default) or 10. Your own Stingers don't change.
Gamepad support – throttle, rudder, pitch and roll work on any axis, and the triggers can be bound to weapons and other actions. Throttle Hold keeps the throttle where you leave it.
Xbox gamepad defaults – right trigger fires, left trigger locks targets, the right stick flies (pitch and roll), the left stick climbs, descends and turns. The D-pad changes the view (up cockpit, right chase, left first person) and works the landing gear (down). Clicking the left stick opens the bay doors, clicking the right stick releases the EFAMs. Prefer flying with the left stick? Change "Fly with" in the pause menu under Options > Controls. Everything can be rebound or reset to default.
Menus on the gamepad – Start pauses and unpauses. The main menus, the pause menu and the FARP screen all work with the D-pad, A and B.
Controllers can be connected while the game is running. If yours drops out in a single player mission, the game pauses.
Intro and victory films work again – the Steam version is missing the program that played them, so the mod plays the game's own files. No codecs or extra downloads.
Model Viewer (main menu) – look at 229 of the game's models from every side: helicopters, aircraft, vehicles, ships, people, weapons, buildings and more, intact, damaged or destroyed.
Update Game in the main menu is now Mod Updates and opens this page (the game's own update server is gone).
Map Height Colours (toggle) – shows the cockpit map's green-to-red ground height colours on the HUD map in the outside views.
Mouse sensitivity slider for flight control.
Paperdoll selection (1/2) – choose between two different damage/helicopter art sets.
Map icon size scaling (0.5x–1.25x), unified across MFD and HUD.
Graphics settings at their maximum are marked (MAX in the pause menu, * in Options > Video).
Pause menu reordered to Resume, Restart, Options, Quit.
Live preview while paused – changing Haze or View Distance in the pause menu shows the effect immediately without unpausing.
"Flight Stick" option renamed to "Joystick" for clarity.
Credits updated to include "Mod by PR3DAT0R".
Removed
Grass Draw Distance option (removed after testing showed the engine caps grass density regardless of setting; the underlying crash-guard was kept).
Art
Custom HUD, MFD, weapon-lock, and FARP textures, plus an additional paperdoll (damage-model) art set.
Install
Download C4Widescreen_v71b.zip from the Releases page.
Copy C4Widescreen.asi, C4Widescreen.ini, dsound.dll and the art folder into your Comanche 4 install directory. dsound.dll is Ultimate ASI Loader by ThirteenAG (MIT licence), included in the download.
Updating? Replace C4Widescreen.asi and keep your own C4Widescreen.ini to keep your settings.

Licence
The source code is free software under the GNU LGPL, version 2.1 or later (see LICENSE). You may use, change and share it; if you share a changed version, share its source too.
The film decoder (src/bink.h) is derived from FFmpeg, also LGPL 2.1 or later.
The pictures in the art folder were drawn by PR3DAT0R and are licensed under CC BY 4.0: anyone may use and change them, with credit. See NOTICE.md.
Build instructions are in BUILDING.md.

Security note
This mod ships only as an .asi plugin plus data files — it never includes or redistributes a modified copy of the game's own executable.
This is an unofficial fan project. It isn't affiliated with or endorsed by NovaLogic or the game's current rights holders. You need your own copy of the game.
