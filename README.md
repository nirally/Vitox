<p align="center"><img src="docs/images/vitox-splash.png" alt="Vitox - PlayStation Vita Runtime" width="700"></p>

# Vitox

**Vitox** is a PlayStation Vita runtime for the **Xbox Series X|S** and, as an experiment, the **Xbox One** (Developer
Mode). It packages the [Vita3K](https://github.com/Vita3K/Vita3K) emulator core as a UWP app with a console-friendly library
launcher, so commercial Vita games and homebrew can be installed from a USB drive and played on an Xbox. The same
package works on all of them. Xbox One support is experimental and has **only been tested on the Xbox One X**.

> **Alpha (version 0.6).** Vitox is in alpha and will keep getting updates. Not every game runs correctly yet, so
> expect bugs and games that do not start. If you find a bug, please report it in
> [Issues](https://github.com/nirally/Vitox/issues) (game name, title ID and what happened) so it can be fixed.
> Download the latest build (`vitox-0.6.zip`) from [Releases](https://github.com/nirally/Vitox/releases).

---

## The launcher

<p align="center"><img src="docs/images/launcher-library.png" alt="The Vitox library launcher on Xbox" width="900"></p>

<p align="center">(Video showcase of the app plus a short gameplay of Gravity Rush: https://youtu.be/IHn02udTHqA)</p>

The library shows every installed game with its artwork. Press **A** to start a game, **Menu** for per-game
options, **RB** for Settings, and the **+** tile to install games from a USB drive. In game, press **R3** for
the Vitox quick menu, and **L3** to show a cursor that simulates the Vita's touch screen. With a
[wireless DualShock 4](#wireless-dualshock-4-optional) the button hints switch to ✕ ○ □ △ and L1 / R1.

## Highlights

- **Vita3K core on Xbox UWP**: the upstream Vita3K core (CPU via Dynarmic JIT, HLE modules, GXM renderer) runs
  inside the Xbox app sandbox, with the console's W^X / JIT rules, codeGeneration capability and the 5 GB game
  memory limit.
- **Vulkan on Xbox through Mesa Dozen (Vulkan-on-D3D12)**: a WindowsStore build of Mesa 26.2.5 `dzn`, patched
  for the Xbox GPU (see `mesa/`). Fixes include 16-bit precision handling, aligned vertex input
  (vertex repacking in the Vita3K core), depth-surface handling and PSO compatibility.
- **Xbox One support (experimental, only tested on the Xbox One X)**: Direct3D 12 on the Xbox One X stops at Shader Model 5.1, so Vitox translates the game shaders to
  HLSL and compiles them on the console instead of using DXIL. Vitox picks the right path by itself. See
  [Xbox One (experimental)](#xbox-one-experimental).
- **Import gating**: every Vita system-library function (NID) a game calls is explicitly selected and
  reviewed (`core/core-probe/vitox_import_dispatch.cpp`); unselected calls stop the game cleanly instead of
  running unknown code. Network/ad-hoc features stay disabled (no real network traffic).
- **Library launcher** (D3D12 + Direct2D): game cards with artwork, per-game options, an in-game quick menu
  (press **R3**) and a "Return to Launcher" flow.
- **First setup**: Vitox downloads the three PS Vita firmware files it needs from Sony's servers (or takes them from a
  USB drive), then asks where games should be installed.
- **Games on a USB drive**: install games to a USB drive and play them straight from it, so they take no space on the
  Xbox, and move installed games between the Xbox and the drive. See [Games on a USB drive](#games-on-a-usb-drive).
- **USB installer**: the "+" tile installs `.zip` / `.vpk` archives from a USB drive: games, updates,
  DLC and homebrew. NoNpDrm dumps are decrypted during installation (PFS, as upstream Vita3K does).
- **Settings**: controller remapping and stick dead zones, internal resolution upscaling up to 4K (1x–4x),
  asynchronous shader compilation and shader pre-warming (with a loading screen), a performance statistics
  overlay (FPS / memory / CPU), library options (game storage, hide homebrew), launcher sounds on/off, SteamGridDB artwork (your own API key).
- **Per-game settings**: resolution, shader options and overlay can be set per title; uninstall with or
  without save data.
- **Saves, trophies, DLC**: save data and trophies are stored as on Vita3K; trophy unlocks show a banner
  (top-left, so it never covers the statistics overlay); DLC is found in `ux0:addcont/<TITLE_ID>`. DLC and the trophy banner are verified on console.
- **Audio** through an XAudio2 backend, **controllers** through Windows.Gaming.Input.
- **Wireless DualShock 4 (optional)**: a Raspberry Pi Pico W bridges a DS4 to the Xbox over your Wi-Fi, with the
  touchpad (front and rear touch, with an on-screen touch indicator), motion controls, lightbar and battery. See
  [Wireless DualShock 4](#wireless-dualshock-4-optional).
- **Touch screen**: press **L3** in game to show a cursor that simulates touch. Move it with the left stick and press **A**
  to tap; press **L3** again to hide it.

## Tested games

Tested on an Xbox Series X. For the Xbox One, see [Xbox One (experimental)](#xbox-one-experimental).

| Game | Title ID | Region | Status | Notes |
|---|---|---|---|---|
| VA-11 HALL-A: Cyberpunk Bartender Action | PCSE00756 | US | ✅ Playable | Tutorial + chapters, saves, trophies, 30-minute stability run |
| Danganronpa Another Episode: Ultra Despair Girls | PCSE00692 | US | ✅ Playable | Picture, sound and movies OK; save/load OK |
| Persona 4: Dancing All Night | PCSE00764 | US | ✅ Playable | Models, rhythm sync and input timing OK; save/load OK; DLC works |
| Gravity Rush | PCSA00011 | US | ✅ Playable | Geometry, lighting and character colours fixed; title screen needs a touch (press **L3** for the touch cursor) |
| Catherine: Full Body | PCSG01179 | JP | ✅ Playable | Gameplay, menus and text OK; settings survive a restart, story save/load not yet tested |
| Persona 3: Dancing in Moonlight | PCSE01274 | US | ✅ Playable | Plays without issues |
| Persona 5: Dancing in Starlight | PCSE01275 | US | ✅ Playable | Plays without issues |
| Hatsune Miku: Project DIVA X | PCSE00867 | US | ✅ Playable | Plays without issues |
| WipEout 2048 | PCSA00015 | US | ✅ Playable | The Game Mode menu is touch-only: press **L3** for the touch cursor and tap a mode (needs 0.2 or later) |
| Uncharted: Golden Abyss | PCSA00029 | US | ✅ Playable | Looks great, including at upscaled resolutions (the speckle and rainbow glitches are fixed in 0.3) |
| Killzone: Mercenary | PCSA00107 | US | 🟡 In-game | Campaign plays. Corrupted textures, lag spikes, slow texture loading and the smeared glow around text are fixed in 0.3; more work is still planned |
| Ridge Racer | PCSE00001 | US | ✅ Playable | Plays without issues (needs 0.3 or later) |
| Run Sackboy! Run! | PCSA00490 | US | ✅ Playable | Runs at 60 FPS (needs 0.3 or later). At the title screen, press **A** to dismiss the empty message box |
| Metal Gear Solid HD Collection | PCSE00020 | US | ✅ Playable | MGS2 and MGS3 both start from the collection menu (needs 0.4 or later) |
| LittleBigPlanet PS Vita | PCSA00017 | US | 🟡 In-game | Boots and plays; some backgrounds draw black (needs 0.4 or later) |
| God of War Collection | PCSA00126 | US | 🟡 In-game | Collection menu and God of War gameplay work (needs 0.4 or later); God of War II not fully tested yet |

**Other games may work too — they simply have not been tested yet.** If you run another game with Vitox
(working or not), please let me know (open an issue) with the game, its title ID and what you saw, so I can add
it to the table.

## Installing on Xbox

These steps assume your Xbox Series X|S or Xbox One is already in **Developer Mode**.

1. Download `vitox-0.6.zip` (or the newest release) from [Releases](https://github.com/nirally/Vitox/releases) on your PC and extract it. It
   contains `Vitox_<version>_x64.msix` (the app), its certificate (`.cer`) and `Microsoft.VCLibs.x64.14.00.appx`
   (a required dependency), plus a `ds4-bridge` folder for the optional [wireless DualShock 4](#wireless-dualshock-4-optional).
2. On the Xbox, open **Dev Home** and note the **Remote Access** address (enable *Remote Access* in Dev Home
   settings if needed, and set a username and password).
3. On the PC, open that address in a browser (for example `https://192.168.1.50:11443`) to open the
   **Xbox Device Portal**, and sign in.
4. In **Home > My games & apps**, choose **Add**, select the `.msix` file and press **Next**. Add
   `Microsoft.VCLibs.x64.14.00.appx` as a dependency, then press **Start** and wait until the installation completes.
5. On the Xbox, find **Vitox** under *Games & apps*. Set it to run as a **Game** (press the Menu button on the tile >
   *View details* > *App type: Game*) so it gets the full game memory. On an **Xbox One**, also do the step in
   [Xbox One (experimental)](#xbox-one-experimental), or games will not start.
6. Start Vitox. The first setup gets the PS Vita firmware (see [Firmware](#firmware)) and asks where games should be
   installed (see [Games on a USB drive](#games-on-a-usb-drive)); then install your games with the **+** tile from a
   USB drive.

To update, install the new `.msix` the same way; your games, saves and settings are kept.

## Firmware

Vitox needs three PS Vita firmware files to run games. On the first start the **Welcome to Vitox** screen offers two ways
to get them:

- **Press A to download them.** Vitox gets the files from Sony's official update servers (about 320 MB) and checks each
  one before installing it. The Xbox needs an internet connection and about 1 GB of free space. If the download stops,
  the files marked READY are kept, so you can simply try again.
- **Press X to use a USB drive.** Download the files on a PC (right click each link -> "Save link as..."), copy them to a
  USB drive (any name, any folder) and connect it to the console:

| Package | Download (official Sony server) |
|---|---|
| System software 3.74 | [PSVUPDAT.PUP](http://dus01.psv.update.playstation.net/update/psv/image/2022_0209/rel_f2c7b12fe85496ec88a0391b514d6e3b/PSVUPDAT.PUP) |
| Pre-installed package 3.74 | [PSP2UPDAT.PUP (preinst)](http://dus01.psp2.update.playstation.net/update/psp2/image/2022_0209/pre_efd1ef6c1cc2fe92e72e9e783e421237/PSP2UPDAT.PUP?dest=us) |
| Font package | [PSP2UPDAT.PUP (fonts)](http://dus01.psp2.update.playstation.net/update/psp2/image/2022_0209/sd_59dcf059d3328fb67be7e51f8aa33418/PSP2UPDAT.PUP?dest=us) |

Two of these files have the same name, so rename one (for example `PREINST.PUP`); Vitox recognises each file by its
contents. See also the [Vita3K Quickstart guide](https://vita3k.org/quickstart#firmware).

## Games on a USB drive

After the firmware, Vitox asks **Where should games be installed?** If you used an older version of Vitox, you get only
this question.

- **This Xbox**: games go to the console's DevelopmentFiles storage, as before.
- **USB drive**: games are installed to the drive and played straight from it, so they take no space on the Xbox.

Press **B** to decide later. You can change the answer at any time in **Settings > Library > Game Storage**.

**Moving games:** if you choose the USB drive and already have games on the Xbox, Vitox offers to move them (and back
again if you switch to the Xbox). Pick the games you want; each one is copied and checked first, and only then is the old
copy deleted. Do not remove the drive or turn off the Xbox while games are being moved.

Good to know:

- **Saves and trophies always stay on the Xbox**, so moving a game does not touch them.
- You can plug the drive into another Xbox that has Vitox 0.6 and play its games there. Saves do not travel with the
  drive.
- Format the drive as **NTFS or exFAT** for media use. Vitox only uses its own folder, `Vitox`; your other files are not
  changed.
- Keep the drive connected while you play. If it is not connected, its games cannot be started until you connect it again.
- Homebrew apps are always installed on the Xbox.
- The archives you install from can be on the same drive.

## Xbox One (experimental)

The Xbox One uses the same package as the Xbox Series X|S. Support is **experimental** and has
**only been tested on the Xbox One X**:

- **Xbox One X**: tested, see the table below.
- **Xbox One and Xbox One S**: **not tested yet**. Vitox should install and use the same path as on the One X, but the
  graphics chip of these consoles is much weaker, so expect lower frame rates, and some games may not run. If you try
  one, please open an issue and tell us how it went.

**Needed once:** in Dev Home, set the console's **default app type** to **Game**, then restart the console. Without it, the
One X gives Vitox no Direct3D 12 and games do not start (setting only Vitox to *Game* was not enough on our console).

| Game | Result on Xbox One X |
|---|---|
| Gravity Rush | Mostly 30 FPS, with occasional frame dips into the 20s |
| Persona 3: Dancing in Moonlight | 30 FPS |
| VA-11 HALL-A | 30 FPS |
| Catherine: Full Body | 30 FPS |

These were short tests, and the other games under [Tested games](#tested-games) were only tested on an Xbox Series X.
The first start of a game can take longer on the One X, because its shaders are compiled on the console; they are kept
for the next start. Playing from a USB drive was tested on the Series X and the One X.

## Wireless DualShock 4 (optional)

The Xbox cannot pair a DualShock 4 by itself, so Vitox uses a small **bridge**: a Raspberry Pi Pico W connects to
the DS4 over Bluetooth and sends it to the Xbox over your Wi-Fi. You get the touchpad (front touch, and rear touch
while you hold a button), motion controls (for example Gravity Rush's gravity shifting), the lightbar and the
battery level. Your Xbox controller keeps working next to it. Skip this section if you play with an Xbox
controller only.

### What you need

- A **Raspberry Pi Pico W** (or **Pico WH**, the same board with pins). It must be the **W** model, which has the
  radio; the plain Pico will not work.
- A **micro-USB cable that carries data** (some cables only charge) and a Windows PC for the one-time setup.
- A **2.4 GHz Wi-Fi network** (WPA2 or open) that the Xbox is on too. The Pico W cannot join 5 GHz networks, and
  "guest" or "client isolation" networks block the bridge.
- A **DualShock 4** (PS4 controller).

### 1. Set up the Pico (once, on a PC)

1. In the extracted release, open the `ds4-bridge` folder and double-click **`flash-picow.bat`**.
2. When it asks: hold the small white **BOOTSEL** button on the Pico, plug the Pico into the PC, and let go once a
   drive called **RPI-RP2** appears. The script copies the firmware by itself.
3. When it asks, type your **Wi-Fi name** and **password**. They are sent to the Pico over the USB cable and stored
   on it (nowhere else). The script ends with "Connected to '…'. The bridge is at 192.168.x.x".
4. Unplug the Pico and power it from any USB port or phone charger. A **USB port on the Xbox** works well.

The Pico's green LED shows its state: **double blink** = Wi-Fi not set up, **fast blink** = joining Wi-Fi,
**slow blink** = ready, no controller, **steady** = controller connected.

### 2. Pair the DualShock 4 (once)

1. Turn off any other device the DS4 was paired with (a PS4, or another bridge), so it cannot grab the controller.
2. On the DS4, hold **SHARE** and **PS** together for about 5 seconds, until the lightbar flashes in quick double
   blinks.
3. After a few seconds the lightbar turns **dim blue** and the Pico's LED stays on: paired.

From now on, just press **PS** to turn the DS4 on and it reconnects to the bridge.

### 3. Turn it on in Vitox (once)

1. In Vitox press **RB** for **Settings** and open **DS4 Bridge**.
2. Set **Use a DS4 Bridge** to **ON**. The bridge `vitox-ds4-picow` is found automatically and shows
   **Connected**; the lightbar turns **green** while Vitox uses the controller.

### Playing

- **Buttons and sticks** work like on a Vita (✕ ○ □ △, L / R, Start = OPTIONS, Select = SHARE).
- **Touchpad = the front touch screen**: the whole touchpad maps to the whole screen. While a finger is on the
  touchpad, a **touch indicator** shows where you touch (Settings > DS4 Bridge > Touch Indicator).
- **Rear touch panel**: hold the **touchpad click** (default) and touch the touchpad. You can choose another hold
  button (SHARE, PS) or turn rear touch off in Settings > DS4 Bridge > Rear Touch.
- **Motion** (gyroscope and accelerometer) works in games that use the Vita's motion sensors.
- **R3** opens the Vitox quick menu, just like on the Xbox controller.
- **Lightbar**: dim blue = connected but Vitox is not listening, green = playing, orange = battery 10–20 %,
  red blinking = battery below 10 %. You can charge the DS4 over USB while you play.

### If something does not work

| Problem | What to do |
|---|---|
| Pico LED keeps blinking fast | Wrong Wi-Fi password, or a 5 GHz network. Run `flash-picow.bat -WifiOnly` to enter it again. |
| Vitox shows "Searching" | Pico and Xbox must be on the same network. Router "client isolation" or a guest network blocks it. You can also type the Pico's IP address in Settings > DS4 Bridge > Bridge (press □ / X). |
| The lightbar stays off or blinks white | The DS4 is not paired with this Pico: hold SHARE + PS again. |
| Wrong network or a new router | `flash-picow.bat -WifiOnly` changes only the Wi-Fi; the DS4 pairing is kept. |
| Firmware update | `flash-picow.bat -NoWifi` updates the firmware and keeps the Wi-Fi and pairing. |

A Raspberry Pi (for example a Pi 3B) can be the bridge instead of a Pico W: see
[docs/ds4-bridge-pi-setup.md](docs/ds4-bridge-pi-setup.md). The details of the Pico firmware are in
[docs/ds4-bridge-picow-setup.md](docs/ds4-bridge-picow-setup.md), and the network protocol is in
[docs/ds4-bridge-protocol.md](docs/ds4-bridge-protocol.md).

## Screenshots

Captured on an Xbox Series X console running Vitox.

| | |
|---|---|
| ![Catherine: Full Body](docs/images/catherine-full-body.webp) | ![Uncharted: Golden Abyss](docs/images/uncharted-golden-abyss.webp) |
| ![Gravity Rush](docs/images/gravity-rush.webp) | ![Persona 3: Dancing in Moonlight](docs/images/persona3-dancing.webp) |

## How it works

```
Xbox (Dev Mode, UWP app "Vitox")
 ├─ app/      launcher UI, settings, USB installer, presenter, input, audio glue  (C++/WinRT, D3D12, D2D)
 ├─ core/     Vita3K core build for WindowsStore + Vitox launcher core           (CMake, static libs)
 │    ├─ core-build/CMakeLists.txt   builds Vita3K sources; small source substitutions are applied
 │    │                              at build time (the Vita3K checkout itself stays unmodified)
 │    ├─ core-probe/                 session launcher, import dispatch/gating, NoNpDrm, firmware staging
 │    ├─ compat/                     UWP replacements (BCrypt instead of OpenSSL, XAudio2, offline shims, ...)
 │    └─ sdl-shim/                   the few SDL functions Vita3K needs, without SDL
 ├─ mesa/     patch for Mesa 26.2.5 Dozen (Vulkan on D3D12) built for WindowsStore / Xbox
 └─ tools/xbox/  PC-side test harness (Windows Device Portal: deploy, launch, logs, screenshots, backups)
```

The Vita3K core is used unmodified from upstream commit
`c7a3caf59198d2ef104438cef75afc6dc4d93611`; every Xbox-specific change is either in this repository's own
sources or applied as a checked substitution by `core/core-build/CMakeLists.txt` (a build fails if the upstream
text it expects has changed).

## Building (overview)

Requirements: Windows 11, Visual Studio 2026 (C++ UWP workload, Windows SDK), CMake, Python 3, an Xbox in
Developer Mode.

1. Clone Vita3K at the commit above (with submodules) next to this repository.
2. Build Mesa 26.2.5 Dozen for WindowsStore with `mesa/vitox-uwp-mesa-26.2.5.patch` → `vulkan_dzn.dll`,
   and take `dxil.dll` and `d3dcompiler_47.dll` (x64) from the Windows SDK redistributables; put all three in `app/m6a/`.
3. Configure and build the core: `core/core-build` with CMake (x64, Release) → static libraries.
4. Build the app: `app/scripts/build.bat` (signs the package with your own test certificate; the certificate
   and its password are not part of this repository).
5. Deploy the `.msix` through Device Portal (or `tools/xbox/VitoxXbox.ps1 prepare -Deploy`).

Games, firmware files and licenses are **not** included. Use your own legally dumped games and the official
PS Vita firmware.

## Credits

- [Vita3K](https://github.com/Vita3K/Vita3K) and its contributors: the emulator core this project is built on.
- [Dynarmic](https://github.com/lioncash/dynarmic), [Mesa](https://www.mesa3d.org/) (Dozen),
  [psvpfstools](https://github.com/motoharu-gosuto/psvpfstools), miniz and the other libraries Vita3K uses.
- [Vita3K-Plus](https://github.com/nckstwrt/Vita3K-Plus) by nckstwrt: several Killzone: Mercenary fixes (texture
  copies, shader maths, mip level selection) follow the approach of that fork, and 0.4 includes several of its shader
  translation and video/audio fixes.
- [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross): translates the game shaders for the Xbox One.
- [SteamGridDB](https://www.steamgriddb.com/) for optional artwork.

Vitox is not affiliated with Sony, Microsoft or the Vita3K team. "PlayStation" and "PS Vita" are trademarks of
Sony Interactive Entertainment.

## License

Vita3K is licensed under the GNU GPL v2 (or later); Vitox builds on it and is distributed under the same terms
(GPL-2.0-or-later).
