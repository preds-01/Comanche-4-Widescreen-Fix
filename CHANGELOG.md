# C4Widescreen – Changelog

A widescreen / high-resolution / feature mod for Comanche 4 (NovaLogic, 2001).

**Current version: v72.**

## New in v72
- **HUD Opacity** (0–100%) – fades the information around the screen, the waypoint markers, the green fixed sight in the centre and the map in the outside views.
- **Reticle Opacity** (0–100%) – fades the weapon reticles and lock marks separately.
- Both are on the Mod page of the options and can be changed in the middle of a mission. Cockpit screens and mission messages always stay solid.

---

# All features

Entries marked **[NEW]** were added or changed in v71b, compared with v63g.

## Display & Rendering
- Borderless windowed mode at native desktop resolution, replacing the game's fixed 4:3 rendering.
- **[NEW]** **Resolution and Aspect Ratio in the pause menu** – change them in the middle of a mission, without going back to the main menu.
- **HD HUD** – redraws HUD panels at high resolution instead of the original low-res bitmaps, with panel layout kept centered/4:3-correct rather than stretched to the screen edges.
- **[NEW]** **Centred HUD Text** (toggle) – HUD numbers and waypoint letters sit in the middle of their boxes and circles.
- **[NEW]** **Map Height Colours** (toggle) – shows the cockpit map's ground height colours on the HUD map in the outside views.
- **HD MFD** – higher-resolution cockpit MFD/camera-screen textures and gauges, independently toggleable from the main HUD setting.
- **HD Water Reflections** – improved-resolution water reflection rendering. **[NEW]** They now reach as far as your View Distance.
- **HD Main Menu Fonts** – menu text redrawn in high resolution. **[NEW]** The big menu titles are now made from the game's own letters, so the Serpentine font file is no longer included.
- **[NEW]** **HD menu mouse cursor.**
- **[NEW]** **Sharper cutscenes** – the location captions are redrawn in high resolution, and fades between shots are no longer blocky.
- **[NEW]** **Intro and victory films work again** – the Steam version is missing the program that played them, so the mod plays the game's own files. No codecs or extra downloads.
- Mission-entry loading screen and the post-mission "reloading" screen both corrected to 4:3 with black-bar letterboxing instead of being stretched to 16:9/21:9.
- Bigger, scalable minimap icons, unified in size between the cockpit MFD and the third-person HUD map (0.5x / 0.75x / 1x / 1.25x).

## Gamepads & Joysticks [NEW]
- **Full Xbox gamepad support** – fly, fight and use the menus without touching the keyboard.
- Throttle, rudder, pitch and roll can each be put on any axis, and the triggers can be bound to weapons and other actions.
- **Fly with** – choose whether the left or right stick flies the helicopter.
- **Throttle Hold** – keeps the throttle where you leave it.
- The main menus, pause menu and FARP screen work with the D-pad, A and B.
- Controllers can be connected while the game is running. If yours drops out in a single player mission, the game pauses.
- Reset to Default for the Controls page.
- New default layout for Xbox pads (everything can be rebound):

| Control | Action |
|---|---|
| Left stick | Climb / descend, turn |
| Right stick | Pitch, roll |
| RT / LT | Fire / lock target |
| A / B | Jump / break lock |
| X / Y | Next / previous weapon |
| LB / RB | Look lock / flares |
| D-pad up / right / left | Cockpit / chase / first person view |
| D-pad down | Landing gear |
| Left / right stick click | Bay doors / release EFAMs |
| Back / Start | Objectives / pause menu |

## Gameplay / Bug Fixes
- **FLIR Model Fix** (toggle) – fixes a long-standing engine bug where the target camera/FLIR view always shows an object's "destroyed" model regardless of its real damage state. Switchable from the Mod menu and the pause menu.
- **Grass-rendering crash fix** – patches a stack-overflow bug in the grass-patch uploader that could crash the game at higher grass settings; kept as a permanent background fix.
- **[NEW]** Fixed Cockpit FOV, its keys, mouse sensitivity and map icon size resetting every time the game starts.
- **[NEW]** Fixed terrain that could go missing at the screen edges with an FOV above 100%.
- **[NEW]** Fixed the option menus being stuck at around 64 fps.
- **[NEW]** Fixed the size of the HUD map arrows.
- **[NEW]** Fixed a likely cause of a crash after changing pilots.
- **[NEW]** Fixed the "recent messages" text (the one shown when pressing R) running out of its box on widescreen.
- Fixed keybinding categories in the Bindings menu (previously miscategorized/ungrouped).
- Fixed missing Key/Stick bind boxes for Cockpit FOV entries in the Bindings menu.
- Fixed a stretched/misaligned joystick-device-name button on the Controls > Joystick screen.
- Fixed a delay/lockout bug on main-menu button clicks (now a configurable click-lock duration).
- Reset-to-default now correctly restores all keybindings, including mod-added ones.

## New Options & Controls
- **[NEW]** **Model Viewer** (main menu) – look at 229 of the game's models from every side: helicopters, aircraft, vehicles, ships, people, weapons, buildings, vegetation and more, intact, damaged or destroyed.
- **[NEW]** **Third Person FOV** (70%–150%) for the outside views. The FOV keys change whichever view you are in.
- **[NEW]** **Third Person Height** – raises or lowers the camera behind the helicopter (-3 m to +5 m).
- **[NEW]** **Cockpit Cursor Limit** – lets the cockpit cursor go all the way to the bottom of the screen.
- **[NEW]** **AI Stinger Tracking** – choose how sharply enemy Stinger missiles can turn. Your own Stingers don't change.
- **[NEW]** **Unlock All Missions** (Single Player) – opens every mission for the current pilot. Your pilot file is backed up first.
- Cockpit FOV adjustment, with dedicated keybinds (default Numpad +/-) and joystick-button binding support.
- Mouse sensitivity slider for flight control.
- Paperdoll selection (1/2) – choose between two different damage/helicopter art sets.
- Map icon size scaling (0.5x–1.25x), unified across MFD and HUD.
- Pause menu reordered to Resume, Restart, Options, Quit.
- Live preview while paused – changing Haze or View Distance in the pause menu shows the effect immediately without unpausing.
- **[NEW]** Graphics settings at their maximum are marked.
- **[NEW]** "Update Game" in the main menu is now "Mod Updates" and opens the GitHub page (the game's own update server is gone).
- **[NEW]** "Keep Mouse in Window" moved to the Mod page.
- **[NEW]** New default settings: 1x view distance, Extreme terrain detail, High shadows, 240 fps in missions, AI Stinger Tracking at 25°/s and a full screen cockpit cursor.
- "Flight Stick" option renamed to "Joystick" for clarity.
- Credits updated to include "Mod by PR3DAT0R".

## Removed
- Grass Draw Distance option (removed after testing showed the engine caps grass density regardless of setting; the underlying crash-guard was kept).

## Art
- Custom HUD, MFD, weapon-lock, and FARP textures, plus an additional paperdoll (damage-model) art set.

## Open source [NEW]
- The source code is now available under the LGPL 2.1 or later, and the art under CC BY 4.0 (free to use with credit).

---

### Install
Copy `C4Widescreen.asi`, `C4Widescreen.ini`, `dsound.dll` (Ultimate ASI Loader) and the `art` folder into your Comanche 4 install directory.

### Updating from an older version
Replace `C4Widescreen.asi` and the `art` folder. Keep your own `C4Widescreen.ini` to keep your settings, or use the new one to get the new defaults. On an Xbox pad, the new buttons are set when you start a mission; pilots with their own button setup keep it.

### Security note
This mod ships only as an .asi plugin plus data files — it never includes or redistributes a modified copy of the game's own executable.
