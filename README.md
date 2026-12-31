# Mt. Hood 'Squatch Hunter — Wii U Edition (Lighter v1)

A native **Wii U homebrew** arcade light-gun game featuring **16-bit widescreen pixel art** (`427×240` scaled crisp nearest-neighbor to `854×480` GamePad / `1280×720` TV), seamless **GamePad Touchscreen ↔ Wii Remote IR** hybrid play, dynamic **TV/GamePad speaker routing**, rumble, and **4 iconic Mt. Hood locations**!

> **Download & Play:** Grab [`mt_hood_squatch_hunter.wuhb`](mt_hood_squatch_hunter.wuhb) for **Aroma** (copy to `sd:/wiiu/apps/mt_hood_squatch_hunter.wuhb`) or [`mt_hood_squatch_hunter.rpx`](mt_hood_squatch_hunter.rpx) for **Cemu**.

## Screenshots (Captured from the Desktop SDL2 Harness)

| Title Screen | Location Select |
| :---: | :---: |
| ![Title Screen](docs/wiiu_01_title.png) | ![Location Select](docs/wiiu_02_loc_select.png) |

| 1. Trillium Lake (Dawn Mist) | 2. Timberline Lodge (Alpine Snow) |
| :---: | :---: |
| ![Trillium Lake](docs/wiiu_03_trillium.png) | ![Timberline Lodge](docs/wiiu_04_timberline.png) |

| 3. Ramona Falls (Emerald Falls) | 4. Lost Lake Camp (Moonlit Camp) |
| :---: | :---: |
| ![Ramona Falls](docs/wiiu_05_ramona.png) | ![Lost Lake Camp](docs/wiiu_06_lostlake.png) |

| Golden 'Squatch + Streak + Hiker Decoy | TV Standby (Touch Mode) |
| :---: | :---: |
| ![Golden Squatch Hit](docs/wiiu_07_hit_streak.png) | ![TV Standby](docs/wiiu_08_tv_standby.png) |

| GamePad Ammo Dashboard (Wii Remote Mode) |
| :---: |
| ![GamePad Status Dashboard](docs/wiiu_09_drc_wiimote_status.png) |

## Controls — Seamless Hybrid Play
The game automatically switches between **GamePad Touch** and **Wii Remote TV** mode with zero menu toggles!

| Mode | Active Screen | Audio | Fire | Reload (`0.45 s`) | Pause / Exit |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **GamePad Touch** *(default)* | **Wii U GamePad** (`TV` shows dark standby screen) | **GamePad Speakers only** | Tap targets & menus directly (`+12 px` padding) | **`ZL` / `ZR`** or tap the bottom-left ammo box | On-screen **`II`** / **`+`** (`HOME` exits to Aroma) |
| **Wii Remote TV** *(auto-switches when you move pointer or press a button)* | **TV** with aiming crosshair (`GamePad` shows Ammo Dashboard) | **TV Speakers only** | **`B`** button | **`A`** button | **`+`** button (`HOME` exits to Aroma) |

* **Tap anywhere on the GamePad** while in Wii Remote mode to snap gameplay and audio right back to Touch Mode (the wake-up tap is consumed so you never waste a shot).

## Features (Lighter v1)
- **4 Mt. Hood Locations:** Trillium Lake (Dawn Mist), Timberline Lodge (Alpine Snow — unobstructed summit!), Ramona Falls (Emerald Falls), and Lost Lake Camp (Moonlit Twilight).
- **6-Shot Magazine + Empty Alert:** Tap/press fire at 0 shells for an empty click and flashing `ZL/ZR RLD!` / `A: RELOAD!` warning.
- **Arcade Twists:**
  - **Friendly Decoys** *(Oregon Hikers & Black Bears)* — wastes a shell, resets streak, and deducts `500 pts`.
  - **Rare Golden 'Squatch** — fast `2000 pt` bonus target!
  - **Streak Multipliers** (`X2`, `X3`, `X4`) for consecutive clean hits.
  - **True Peek-a-Boo Cover** — foreground bushes, cattails, and boulders visually hide and shield Sasquatches while ducked down.
  - **Forest Ranger** thumbs-up popup on hits and cheeky **Laughing Sasquatch** taunt on misses.
- **Audio & Haptics:** 48 kHz real-time mono PCM synth (*Mt. Hood Trail Rag* title theme, per-location subtle ambient sounds, decaying SFX with zero stuck notes) + GamePad (`VPADControlMotor`) and Wii Remote (`WPADControlMotor`) rumble.
- **SD Card Save:** High scores for `1-'Squatch Tour` and `2-'Squatch Tour` persist to `sd:/wiiu/apps/mt_hood_squatch_hunter/save.dat`.
- **Zero-Shader Native GX2 Backend:** Built directly on `wut` (`WHBGfx` + `GX2CopySurface` + `sndcore2`) for rock-solid Aroma Home Menu & screenshot compatibility.

## Building from Source

### Wii U (`.wuhb` & `.rpx`) via Docker (`devkitpro/devkitppc`)
```bash
docker run --rm -v "$PWD:/work" -w /work devkitpro/devkitppc:latest make
```

### Linux Desktop Test Harness (SDL2)
```bash
make -f Makefile.desktop
./build/squatch_desktop             # Interactive (mouse = Touch, Q/E/R = reload, Tab = Wii Remote mode)
./build/squatch_desktop --autotest  # Audio tail check + capture screenshots to build/shots/
```

## Planned for v2
- Mt. Hood Summit Ridge blizzard boss finale (Alpha 'Squatch, 15-hit HP bar, snowballs, 3-heart health)
- 60-Second 'Squatch Blitz high-score mode
