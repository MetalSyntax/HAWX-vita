# Tom Clancy's H.A.W.X (PS Vita) — Release v1.1

Native iOS **Mach-O loader** port of *Tom Clancy's H.A.W.X* (Gameloft, iPhone) for the PlayStation Vita. v1.1 adds the shared **extras menu**, **native physical flight controls** injected into the game's own `GamePad`, and a **loading-screen optimization** pass. On real hardware the game boots, creates a pilot profile and flies in-game (tutorial/mission action verified on console).

---

## 📦 Release Package Contents

1. **`hawx.vpk`** (v01.10): PlayStation Vita application package with the Mach-O loader, Objective-C/UIKit runtime, vitaGL renderer, OpenAL/AudioQueue audio layer, extras menu and native controls.
2. **`rebase.bin`**: the **77,629** absolute pointers of the executable that must be moved to the load address.
3. **`binds.bin`**: the **8,267** import slots of the executable and the Apple framework symbol each one calls.
4. **`nib.txt`**: `MainWindow.nib` precompiled to text (window and `EAGLView` setup).

None of these files contain game code or assets. The port itself is now distributed under the MIT License (see `LICENSE` in the repository); the original game remains property of its owners.

---

## 🛠️ What are rebase.bin and binds.bin?

`Hawx` is a non-PIE armv6 executable linked at a fixed address. The loader maps it at `0x98000000`:

- `rebase.bin` (`RBS1`, count, then one address per word) lists the 32-bit words in the executable that hold absolute addresses and must be moved to the new base.
- `binds.bin` (`BND1`) maps each import slot to its external symbol, which the loader resolves to its own native implementation.

Both are generated from your own executable with:

```bash
python3 -I tools/ios_prep.py ux0_data/hawx/game_app/Hawx ux0_data/hawx   # run by tools/stage_data.sh
```

They only match **version 1.1.3** of the game.

---

## 🚀 Player Installation Guide

1. **PS Vita requirements**:
   - Custom Firmware (**Enso 3.60 / 3.65** recommended).
   - `kubridge.skprx` under `*KERNEL` in `ur0:tai/config.txt`.
   - `libshacccg.suprx` in `ur0:data/` (obtainable via **ShaRKBR33D**).

2. **Game assets**:
   - Extract `Payload/Hawx.app/` from your decrypted iOS **1.1.3** `.ipa` (FairPlay `cryptid 0`).
   - Copy its contents to `ux0:data/hawx/game_app/`.
   - Copy `rebase.bin`, `binds.bin` and `nib.txt` from this release to `ux0:data/hawx/`.
   - Layout:
     ```text
     ux0:data/hawx/
     ├── game_app/      (contents of Hawx.app: Hawx, data.bar, *.swf, Info.plist, ...)
     ├── rebase.bin
     ├── binds.bin
     ├── nib.txt
     ├── controls.txt   (optional, see Controls; also written by the extras menu)
     ├── options.txt    (created by the extras menu on first save)
     ├── Documents/     (created on first launch: profiles and settings)
     └── logs/          (created on first launch)
     ```

3. **Install**: install `hawx.vpk` with VitaShell and launch it from the LiveArea. Upgrading from v1.0: just install the new VPK over the old one — saves, `controls.txt` and `options.txt` are kept.

---

## 🎮 Controls

In flight, physical buttons go straight into the game's native `GamePad` (`patch.c`) — no emulated touches, weapons fire the same frame. The six actions are bound in `ux0:data/hawx/controls.txt` (`BUTTON X Y ACTION`, 480×320 game coordinates, up to 6 lines) and can be remapped from the extras menu. Menus use the real touchscreen.

| Input | Action | Status |
| :---: | :--- | :---: |
| **Front Touchscreen** | iPhone touch screen (menus, HUD) | ✅ Working |
| **Left Stick** | Tilt (simulated accelerometer: roll / pitch) | ✅ Working |
| **D-pad / Right Stick** | Roll and pitch | ✅ Working |
| **Cross (✖)** | Cannon | ✅ Working |
| **Circle (●)** | Missile | ✅ Working |
| **Square (◼)** | Switch weapon | ✅ Working |
| **Triangle (▲)** | Target | ✅ Working |
| **R / L Trigger** | Afterburner / Airbrake | ✅ Working |
| **Select + Start** | Extras menu (remap, screen, filter, MSAA, FPS, deadzone, gyro, rotation) | ✅ Working |
| **L + R** | Show/hide the on-screen virtual controls (they keep working) | ✅ Working |

---

## 🚀 Key Improvements in v1.1

- **Extras menu**: the shared `vita_extras_menu` library is now integrated (`source/options.c` + `source/font8x8.c`, sibling checkout required to build). Hold **Select + Start** anywhere to pause into the menu: remap the six flight buttons (with action labels from `controls.txt`), toggle on-screen controls, full-screen vs. original aspect, bilinear/sharp scaling filter, MSAA (applies on restart), FPS counter, FPS limit (unlimited/30/60), stick deadzone, gyro aim (sensitivity/activation/invert) and rotation. Everything persists to `options.txt`/`controls.txt`.
- **Native flight controls**: physical buttons were translated to emulated screen touches; they are now injected into `GamePad::KeyboardKeyPressed/Released` from a `Controls::Update` hook in the same frame (`patch.c`, `PORT_NATIVE_CONTROLS`) — cannon/missile/weapon/target/afterburner/airbrake as real GamePad bits, D-pad and right stick for roll/pitch, left stick as tilt, optional gyro added on top. Menu **Continue** (Cross/Start) is synthesized outside missions so the flow doesn't break.
- **Virtual HUD hiding**: **L+R** hides the gameswf virtual controls natively by clearing `m_visible` in the HUD update hook (`PORT_NATIVE_HUD_HIDE`) instead of filtering draw calls per frame; they stay touchable while hidden and are restored when shown again.
- **60 Hz game timer**: `HawxGame::SetMaxFrameRate` is clamped to 60 instead of being left at the menu's 5 FPS / 40 Hz cap, so gameplay pacing stops depending on menu state (the optional 30/60 cap lives in the extras menu).
- **Loading screens**: logging was the bottleneck during loads — thousands of repetitive `can't find target` lines were written unbuffered, each forcing a seek+write. `log.c` now buffers (16 KiB, 1 s flush, immediate on errors/fatal), collapses repeats in memory and drops the noisy lines from the console mirror. This is the user-visible speedup on the loading screens.
- **Renderer**: VBO CPU copies are now O(1) indexed by buffer id (was a linear scan over 4,096 slots per lookup/convert), texture-env mode is tracked per texture unit, the screen scaler supports the menu's sharp-bilinear filter, and vitaGL runs with triple buffering + the menu-selected MSAA at `vglInit`.
- **Audio thread**: the AudioQueue thread priority was raised to `0x60` so sound callbacks stop competing with the loader/render load.
- **Menu parenting fix**: the previous build switched rotation with **Select + Start** held for 2 s (`rotation.txt`); that combo now opens the extras menu and rotation is one of its saved options.

---

## ⚠️ Known Issues

- **Audio not confirmed**: boot, menus and in-game flight are verified on hardware (`hawx_021.log`: tutorial tracking, extras menu opened in-game), but OpenAL effects/music have not been confirmed on console yet.
- **OpenAL log warning**: `Error creating device/context` appears in the log even though a device is opened.
- **Side bars**: by default the picture shows at 816×544 (aspect kept); full-screen stretch is available in the extras menu.
- **Online features**: Gameloft online services and Game Center are not available.
- **Build dependency**: compiling requires the sibling `menu-extras-vita` checkout at the path hard-coded in `CMakeLists.txt`; players don't need it (it's statically linked into the VPK).

Installation and build instructions: see [README.md](README.md).
