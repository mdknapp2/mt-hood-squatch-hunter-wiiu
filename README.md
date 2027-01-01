# Mt. Hood 'Squatch Hunter — Wii U Edition (v6)

A native **Wii U homebrew** arcade light-gun game featuring **16-bit widescreen pixel art** (`427×240` scaled crisp nearest-neighbor to `854×480` GamePad / `1280×720` TV), seamless **GamePad Touchscreen ↔ Wii Remote IR** hybrid play, **2-Player Couch Mode**, dynamic **TV/GamePad speaker routing**, rumble, **5 iconic Mt. Hood locations**, and **3 unlockable Bonus Stages**!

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

* **Tap anywhere on the GamePad** while in 1P Wii Remote mode to snap gameplay and audio right back to Touch Mode (the wake-up tap is consumed so you never waste a shot).
* **2-Player Couch Mode** *(toggle `2 PLAYERS` on the Title Screen)*:
  * **Dual Wii Remotes (auto-detected when 2 are paired):** **P1** (red/gold crosshair) = Wii Remote 1, **P2** (electric cyan crosshair) = Wii Remote 2 on TV; **GamePad** shows a live **2P Ammo & Score Dashboard** (TV speakers only). Tap the GamePad banner anytime to switch P1 to GamePad Touch!
  * **GamePad + 1 Wii Remote (auto-fallback when 1 Wii Remote is paired):** **P1** = GamePad Touch (`ZL`/`ZR` reload), **P2** = Wii Remote (`B` fire, `A` reload); **both TV and GamePad** display live gameplay (TV + GamePad audio).

## Features (v6)
- **5-Stage Highway 26 Tour + 3 Bonus Stages:** Start at the golf course in Welches and chase the 'Squatch all the way up Mt. Hood:
  `Mt. Hood Resort (Welches Golf)` → **Pub 26 Bonus** → `Trillium Lake` → `Timberline Lodge` → **Charlie's Bar Bonus** → `Ramona Falls` → **Huckleberry Clay Shoot** → `Lost Lake Camp` → **Summit Ridge Boss Finale**!
- **Storyline, Comic Cutscenes & Getaway Scene (10 Beats + Animation):** Follow **The Case of the Knapp's Stolen GEM e4** — starting with an animated Hole 18 getaway cutscene where the `'Squatch` hops into the Knapp's **red & white early 2000s GEM e4** and peels out across the fairway! Illustrated 16-bit comic story cards carry the chase through Pub 26 in Welches, Trillium Lake, Timberline, Charlie's Bar in Government Camp, Ramona Falls, Huckleberry Range, Lost Lake, Summit Showdown, and the Epilogue! (Tap / `B` / `+` to advance or skip anytime.)
- **3 Unlockable Bonus Stages (1P & 2P):**
  - **Pub 26 Beer Heist (Welches):** Sunset Highway 26 covered cedar patio! Stop thirsty 'Squatch bandits from swiping cold pints, dodge the friendly green-apron **Server** (`-500`), smack flying **pepperoni pizza slices**, and save every pint for a **+5000 Perfect Bonus**! Unlocks permanently in Location Select after clearing **Round 1**.
  - **Charlie's Bar Beer Heist (Government Camp):** Stop thirsty 'Squatch bandits behind Charlie's oak bar counter! Don't shoot friendly **Charlie the bartender** (`-500`), smack flying **salted pretzels**, and save every pint for a **+5000 Perfect Bonus**! Unlocks permanently in Location Select after clearing **Round 3**.
  - **Huckleberry Clay Shoot:** Blast flying purple **huckleberry clay discs** and fast golden **pie tins** at Ramona Falls — hit 12+ in 20s for a **+5000 Sharpshooter Bonus**! Unlocks permanently in Location Select after clearing **Round 4**.
- **Live Bonus Targets (1P & 2P):** Shoot pop-up and fly-by bonus targets across Tour, 60s Blitz, Bonus Stages, and Boss battles — **Golden Pine Cone** (`+1500 × streak` arc toss), **Ranger Ammo Drop** (instant full reload + `+500 × streak`), **Blitz Stopwatch** (`+5s` timer up to `99s` + `+750 × streak`), **First-Aid Kit** (`+1` Boss heart + `+1000 × streak`), and the rare **Mt. Hood Saucer** (`+3000 × streak` fly-by).
- **1P & 2P Couch Play:** Play **2P Tour Co-op** (5 locations + 3 Bonus Stages + **24-HP** Summit Ridge Alpha 'Squatch Boss Finale with shared 3-heart health & MVP summary) or **2P 60-Second Blitz Versus** (head-to-head ammo, cyan vs gold crosshairs/ripples/popups, and winner banner!). Solo high scores are kept separate from 2P games and standalone Bonus replays, while beating the Boss unlocks Summit Ridge in either 1P or 2P.
- **5 Mt. Hood Tour Locations + Summit Ridge Boss Finale:** Mt. Hood Oregon Resort (Welches Golf), Trillium Lake (Dawn Mist), Timberline Lodge (Alpine Snow), Ramona Falls (Emerald Falls), Lost Lake Camp (Moonlit Twilight), and **Mt. Hood Summit Ridge** (Blizzard Boss Finale).
- **Summit Ridge Alpha 'Squatch Boss Finale:** Giant 16-bit Alpha 'Squatch with a **15-hit (1P) / 24-hit (2P) HP bar**, incoming **snowballs** you can shoot out of the air (`+250 BLOCK!` / `P1`/`P2 BLOCK!`) vs **3-heart player health**, enraged phase at ≤5 HP (1P) / ≤8 HP (2P), and permanent **Location Select unlock** saved to SD card after beating the 5-stage Tour.
- **60-Second 'Squatch Blitz Mode:** Nonstop high-score arcade rush (solo or 2P Versus!) with rapid-fire waves, rotating through all 5 Mt. Hood Tour backdrops every 12 seconds, higher Golden 'Squatch odds, and a dedicated Blitz high score on SD card.
- **6-Shot Magazine + Empty Alert:** Independent magazines per player; tap/press fire at 0 shells for an empty click and flashing `ZL/ZR RLD!` / `A: RELOAD!` warning.
- **Arcade Twists:** Friendly decoys *(Oregon Hikers & Black Bears)*, rare **Golden 'Squatch** (`2000 pt` base), **Streak Multipliers** (`X2`, `X3`, `X4`), true peek-a-boo foreground cover, Forest Ranger thumbs-up & Laughing Sasquatch taunts.
- **Locked 60 FPS GPU Scaling & Hardware-Ticked Audio:** GX2 hardware textured-quad scaling (`427×240` → crisp nearest-neighbor 1080p/720p TV & 480p GamePad), 48 kHz `AXRegisterAppFrameCallback` audio (*Mt. Hood Trail Rag*, Summit Ridge boss theme, tavern rag for Bonus Stages, per-location ambient audio including Welches fairway breeze & morning birdsong, decaying SFX), and independent GamePad + Wii Remote 1 & 2 rumble.
- **SD Card Save:** High scores (`1-'Squatch Tour`, `2-'Squatch Tour`, `60s Blitz`) and Bonus/Boss unlocks persist to `sd:/wiiu/apps/mt_hood_squatch_hunter/save.dat`.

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
