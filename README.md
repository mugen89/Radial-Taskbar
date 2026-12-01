# Radial Taskbar

A light, native launcher for people who pin too many things. Press the shortcut and your pins appear as a weapon-wheel
style radial menu, or in one of eleven other arrangements. **Skins** replace the whole look, artwork, motion, lettering and
sounds included, and can be made, shared and imported. 76 come with it. [SKINS.md](SKINS.md) is all about them.

- One 2.5 MB program plus one file per skin. No runtime to install, no administrator rights.
- Measured: 5 to 10 MB of memory when idle, 30 to 60 MB while it is on screen, 0% CPU while idle. The first frame is on screen
  10 to 30 ms after the shortcut, with a skin as well.
- C++20, Direct2D + DirectComposition, so every animation runs on the GPU.
- It only goes online when you ask: for the logo of a website you add, to list your GitHub repositories, or to look for an update.

![Skins](docs/skins.png)

![Layouts](docs/layouts.png)

![Styles](docs/styles.png)

## Install

Download `RadialTaskbar-Setup.exe` from the [Releases](../../releases) page and run it. It installs for the current user
only, can start with Windows, and adds an entry to Windows Settings > Apps. `Uninstall.exe` in the program folder removes
it as well.

On first start your taskbar pins are copied in. Nothing is removed from the real taskbar, and the two stay independent:
pinning or unpinning in one never changes the other.

An earlier Radial Taskbar, or the test version Radial Taskbar 2, is replaced: the setup removes it, and its pins, profiles,
looks and skins are taken over.

Updates: Settings > News > Check for updates. Your pins, profiles and settings stay.

## Use

| | |
|---|---|
| **Win + `** tap | Opens and stays open. Click an item, or press the shortcut again to close |
| **Win + `** hold, flick, release | Launches the item you flicked toward (weapon-wheel style) |
| A / D | Turn left / right |
| W / S | Reach out (group, outer ring, next page) / come back in |
| Space, F or Enter | Launch |
| 1 to 9 | Launch by number |
| Q / E, or mouse wheel | Previous / next profile on the layer, skipping locked ones (in page mode the mouse wheel turns pages, except over the profile ring). The direction can be reversed |
| R, or a click of the mouse wheel on the centre | Next layer |
| Inner circle | One arc per profile: click one to switch. In hold mode rest on it for a moment and let go |
| Tab / Shift+Tab | Next / previous item |
| Shift + launch, or middle click on an item | Open a new window even if the app is already running |
| Right click | Open as administrator, file location, unpin, profiles, layers, settings; start, stop or restart a container; a repository's other pages; a folder in another program; run or switch a workflow |
| Esc, click outside, click the empty centre | Close |

Running apps are marked. Picking one switches to its window, and an app with several windows
extends outward so you can choose one. Groups extend the same way.

## Profiles

Every profile is a wheel of its own: work, games, a project. Switch with the mouse wheel, Q and E, or the arcs round the
centre.

- **Layers** hold profiles: the wheel shows one layer at a time, and scrolling, Q and E stay on it. A click of the mouse
  wheel on the centre, or R, moves to the next layer, which opens where you left it. Layers are made, renamed, ordered and
  deleted on the Profiles page, and every profile's card says which layer it is on. With one layer the wheel shows every
  profile, as before.
- **Anchors** decide where the wheel opens. Anchor the layer, and it always opens on the same one (the first, unless you
  choose another). Anchor the profile, and each layer always starts on the same profile (its first, unless you choose
  another on the layer's card). With both, the wheel always starts from the same place; without them, where you left it.
  When an anchored profile or layer is deleted, the first one takes its place.
- **Lock** a profile you only need now and then: the wheel and scrolling skip it until you unlock it. One always stays unlocked.
- **Skins and arrangements per profile**: each one uses the main skin, no skin, or one of its own, and the main arrangement
  or one of its own, say a wheel for work and a carousel for games (Settings > Profiles). Sizes and effects stay the same,
  and the centre keeps its size between profiles that share an arrangement.
- **Move or copy** an item to another profile from its right-click menu on the Pins page, or drag it onto the profile
  (hold Ctrl to copy).
- **Groups**: while a group is open on the Pins page, everything you add goes straight into it, and an app that is already
  pinned moves in with one click.

## Add things to the wheel

- **Right-click a taskbar button**: "Add to Radial Taskbar" appears right above the menu Windows opens, or "Remove from"
  when the app is already on the wheel. With several profiles, click the profile's name at the end of the row to choose
  another one. (Windows 11. Windows does not let other programs put entries inside that menu.)
- **Right-click a file, folder or shortcut** in Explorer or on the desktop > Show more options > Add to Radial Taskbar.
  Shift + right-click opens that menu directly. Send to > Radial Taskbar does the same.
- **The Pins page**: installed apps, files, folders, websites, groups, import from the taskbar, and with the **…** button
  beside Taskbar whatever the connectors you turned on offer: containers, repositories, project folders, games, sound
  outputs and workflows. While none is on, the button leads to them.
- **Drop** files, or a link from a browser, onto the settings window.
- **The pin button** in the centre of the wheel pins the app you were just using.

Both right-click entries can be switched off under Settings > General.

## Connectors

Settings > Connectors links in other services. Every one is off until you turn it on. Each has its own switch: switched
off, its pins stay in your list but leave the wheel, and it is never asked anything. Every section folds away, and
Collapse all / Expand all stays at the top.

- **Docker**: pin a container, or a whole Compose project. A click starts or stops it; it can also start it and open its
  web page once that answers, only start it, or restart it (for all of them, or per pin). Running containers carry the
  same mark as running apps, and the centre says what a click will do. Right-click one for Start, Stop, Restart and its
  web page. When Docker Desktop is not running, the click starts it first. Docker is reached through its own pipe, so no
  console window opens; another engine can be named as `tcp://host:port`.
- **GitHub**: pin a repository. A click opens it, or its releases, issues, pull requests or actions. A user name lists the
  public repositories; a token (fine-grained, read access to metadata) lists the private ones too. The token is
  encrypted for your Windows account, only ever sent to GitHub, and left out of backups.
- **Project folders**: choose the folders your projects live in, and pin any folder inside them. A click opens it in VS
  Code, Explorer or a terminal (Windows Terminal when it is there); right-click for the other two. Git projects are marked,
  and a project's own logo or icon becomes its picture. Nothing inside the folders is read but a few file names.
- **Games**: the games Steam, Epic Games and GOG Galaxy installed, with their covers when the launcher keeps one. A click
  starts the game through its launcher. A profile of its own with the Carousel or Hand of cards arrangement makes a games
  shelf.
- **Sound output**: pin the outputs you switch between, or one Next output item. A click makes it the default for
  everything, calls too; the output in use carries the running mark.
- **n8n**: pin a workflow, with n8n's address and an API key (Settings > n8n API in n8n). A click opens it in the editor,
  or runs it through its webhook or form; right-click to switch it on or off or see its runs. Active workflows are marked,
  and the mark turns red when the last run failed. The key is encrypted like GitHub's.

## Pictures

A website gets its own logo and name when you add it. The program asks the site itself (and loads the picture from
wherever the site keeps it), never a logo service, and you can switch it off under Settings > General. Any item can have a picture of your own instead: choose a file (PNG, JPEG, WebP,
SVG, ICO ...), paste one with Ctrl+V (a copied picture or the address of one), or drop it on the open item, also straight
from a browser. "Auto" rounds full pictures, trims plain margins and puts a plate behind logos that would not be visible;
"As is", "Tile" and "Circle" choose for yourself. A copy is kept beside the settings, and a backup includes it.

## Layouts

| | |
|---|---|
| Radial wheel | the weapon wheel: rings, groups that extend, profiles round the centre. Also as three quarters, half or a third of a circle |
| Side flow, Line strip | on an edge, swelling under the pointer |
| Orbit | planets on tilted orbits round a sun that shows the time |
| Honeycomb | cells under a lens that follows the pointer |
| Carousel | a ring in depth; mouse wheel or A / D turn it |
| Globe | a ball; toward its rim it rolls, the mouse wheel spins it |
| Hand of cards | fanned from below, the focused card rises |
| Corner fan | a quarter wheel in a corner of the screen |
| Galaxy | a turning spiral, the first pins in its core |
| Board | a grid with names, in pages when there are many |
| Drum | a list on a roller, with names |

Every style and every skin works in all of them. Keys, groups, numbers, profiles (the dots) and the right-click menu are
the same everywhere.

## Settings

- **Pins**: profiles, drag to reorder, groups, websites, pictures, arguments, run as administrator, moving and copying between profiles, locks
- **Profiles**: the main skin and arrangement, a skin and an arrangement for every profile, layers, anchors, locks, scrolling direction
- **Layout**: twelve arrangements, centre of the screen or at the mouse pointer, item
  limit per ring and what happens past it (outer ring, unfold on reach, pages), sizes, profiles around the centre
- **Skins**: the gallery, importing, sharing and removing skins, hue / saturation / brightness, sounds
- **Look**: 12 styles (stylized, gamey, minimal) plus your own; slot shape, material, colours,
  opacity, blur, refraction, corners, borders, shadow, icon colour, font
- **Effects**: opening animation, speed, extension on focus, glow, 3D tilt, rim light, particles,
  HUD ticks, scan lines, radar pulse, launch burst, sounds, reduced motion; **background motion** over the darkened
  desktop (digital rain, stars, snow, fireflies, embers, bubbles, petals, bats; the skin's own or one for all)
- **Shortcut**: record any combination; free one-handed combinations are checked live on the PC
- **General**: startup, right-click entries, website logos, switching to open windows, pointer behaviour, backup
- **Connectors**: Docker, GitHub, project folders, games, sound outputs and n8n, each with its own switch (off at first) and what a click does
- **News**: updates and what changed. **Help**: how everything works, in English or Bulgarian. **About**: version and how to reach the author

Everything is stored in `%APPDATA%\RadialTaskbar\config.json`, with the previous version kept beside it as
`config.json.bak`. Export includes the shortcuts and pictures your pins use, so a backup survives a reinstall.

![Settings](docs/settings.png)

## Build

Needs MinGW-w64 GCC (WinLibs UCRT, 13 or newer), CMake and Ninja on PATH:

```powershell
.\build.ps1
```

The results land in `dist\`. Every folder below `skins\` is packed into a `.rskin` file on the way. Regression tests (the keyboard hook, the settings file against busy, damaged and lost
files, pictures and website logos, skins: formulas, damaged archives and files, and the connectors against a stand-in
Docker engine of their own):

```powershell
cmake -S . -B build -DRT_TESTS=ON; cmake --build build
$env:RADIALTASKBAR_DATA = "$env:TEMP\rt-test"; .\build\test_hook.exe; .\build\test_config.exe; .\build\test_picture.exe; .\build\test_skin.exe; .\build\test_connect.exe
```

`RadialTaskbar.exe --check-connectors --user octocat --secret` shows what the connectors find, only asking: Docker's
containers and a GitHub account's public repositories. `--folders <folder> --games --sound --n8n <address>` adds the
project folders inside a folder, the installed games, the sound outputs and whether n8n answers.

`RADIALTASKBAR_DATA` points any copy of the program at a separate settings folder, and lets it run beside the
installed one. `RADIALTASKBAR_LOG` writes a log with opening and frame times.

## How it stays light

The resident process only holds the shortcut, the pins and their pictures. The settings window is a second process that
exits when you close it, and icons are extracted by a short-lived helper into a small cache, so no third-party shell
extension ever loads into the part that stays running. The same goes for website logos (nothing from the network is ever
handled by the resident part) and for the row beside a taskbar menu, whose helper leaves two minutes after its last use. Graphics memory is given back about 25 seconds after the last use. A
keyboard hook exists only while the shortcut is physically held (or if you choose to take over a shortcut Windows uses).

Skins are data, never code. Their pictures are loaded on worker threads, kept on disk in exactly the size they are drawn
(so the next opening takes no time) and leave memory with the rest of the graphics.

Docker, the sound outputs and n8n are asked on a worker thread, and only when the wheel opens on a profile with their
pins and the connector is on; the wheel does not wait for the answer. GitHub, the folders and the games are only ever
read by the settings window: opening one needs no network. Every connector is off until it is turned on.

## Source map

| File | What it holds |
|---|---|
| `src/app.*` | Both processes: tray, single instance, saving, idle clean-up |
| `src/hotkey.*` | RegisterHotKey, and the hook that exists only while the shortcut is held |
| `src/overlay.*` | The transparent window: opening, input, launching, 3D tilt |
| `src/scene.*` | Shared drawing, frosted and liquid glass, particles. `Layout` is the interface a new arrangement implements |
| `src/radial.cpp`, `flow.cpp`, `strip.cpp` | The wheel, the side flow, the line strip |
| `src/arrange.cpp` | The nine other arrangements on one shared base |
| `src/looks.cpp` | Built-in styles |
| `src/skin.*` | What a skin can say: reading `skin.json`, finding, adding and packing skins |
| `src/expr.*`, `src/zip.*` | Formulas and archives, safe with files from strangers |
| `src/skinart.*` | A skin's pictures, fonts and sounds |
| `src/skinview.*` | Draws a skin: layers, lettering, particles |
| `src/bgload.*` | Reads and shrinks pictures in the background for the settings window |
| `src/live.*` | Clock, load and loudness for a skin's instruments |
| `src/icontone.cpp` | Icon treatments: engraved, neon, pixel, sticker ... |
| `src/config.*` | Every setting, JSON load and save |
| `src/shellutil.*` | Shortcuts, installed apps, launching, running windows |
| `src/icons.*` | Background icon loading |
| `src/picture.*` | Pictures people choose: decoding, tidying, keeping copies |
| `src/sitelogo.*` | A website's logo and name |
| `src/connect.*` | Connectors: Docker through its pipe, GitHub's repositories, n8n's workflows, encrypted keys |
| `src/connect_pc.cpp` | Connectors on this PC: project folders, games from Steam, Epic and GOG, sound outputs |
| `src/taskrow.*` | "Add to Radial Taskbar" beside a taskbar button's menu |
| `src/ui.*` | Immediate-mode controls used by Settings and Setup |
| `src/settings*.cpp` | Settings pages |
| `src/update.*` | Looking for a newer version, only when asked |
| `src/install.*`, `setup/` | Installer, uninstaller, and `Uninstall.exe` beside the program |
| `skins/`, `skins-extra/`, `tools/art/` | The bundled skins, those handed out as single files, and the scripts that draw them |
| `src/snapshot.*` | Headless rendering, for example `RadialTaskbar.exe --snapshot out.png --look tactical --items 14 --hover 3` |
