# Enemy stats next to the mini map

A modified version of Bloodborne-Android 2.5.2 (changed December 25, 2026), GPL-3.0-or-later like the original.
Based on bbport by deadinside28 — https://github.com/deadinside28/bloodborne_pc

When you lock on to an enemy, a panel under the Hunter's Atlas mini map shows its name, current and maximum health, defenses,
resistances, and item drops with their chances. If there is no room under the map, the panel goes beside it. It also
works with the map turned off. The switches are in **Menu > Hunter's Atlas > Enemy stats**.

## Get an APK

The files are for version **2.5.2**. The build takes everything it does not change from the released 2.5.2 APK.

**On GitHub (nothing to install):**

1. Fork https://github.com/ducvd89/Bloodborne-Android.
2. In your fork: **Add file > Upload files**. Drag in everything inside the `files` folder, and commit to `main`.
   Check that `.github/workflows/enemy-stats-apk.yml` arrived: some file managers hide folders that start with a dot.
3. **Actions** tab: enable workflows if it asks, pick **Enemy stats APK**, then **Run workflow**.
4. Open the finished run and download the `enemy-stats-apk` artifact. The APK is inside that zip.

**On a Linux PC or WSL** with the Android SDK (platform 35, build-tools 35.0.0), NDK r29 and a JDK:

    git apply enemy-stats.patch
    BB_ANDROID_SDK=<sdk> BB_NDK=<ndk> bash tools/android/build_enemy_apk.sh Bloodborne-2.5.2.apk

## Install

It installs as a second app, **Bloodborne (enemy stats)**, next to the one you have, so your current app and its saves stay as they are.

1. In your current app: **Menu > Storage > Back up saves**.
2. Open the new app and choose the same game folder. If the folder has the `aot` copy of the native code, the new app takes it from there; otherwise it
   asks you to build the native code again.
3. Restore the saves in the new app. From then on the two apps have separate saves.

An APK from a later GitHub run has a different key unless you add the two key secrets named in the workflow file. Android
then asks you to remove the older enemy stats app first, so back up its saves before you do.

## First use: set up lock-on

No public source says where Bloodborne keeps the lock-on target, so the panel finds it by watching R3:

1. Stand near an enemy. Lock on, release, lock on, release, with about a second between presses.
2. Each press that fits raises the count (1/3, 2/3). After three the place is saved and used on every later start.

Until then the panel shows the last nearby enemy that lost health, or the boss whose health bar is up. If it ever follows the wrong enemy,
use **Set up lock-on again** in the menu.

If it does not work, send **Menu > Report a problem**: the lines that start with `Enemy:` in `android-game.log` say what was found.

## What the numbers are

- **Health** is live, scaling included.
- **Defenses and resistances** are the values in the game's NpcParam table. Area, chalice and New Game+ scaling is not added. Slash, blunt and
  thrust are added to the physical defense.
- **Resistance names** (poison, disease, bleed, curse) are those of the game's files. How they map to slow poison, rapid poison and frenzy is not confirmed.
- **Drops** are the enemy's item lots. The chance is the item's share of its lot. `+` means Discovery raises it; how much is not worked out.
  "once" drops a single time, "taken" means you have it.
- **Names** are the game's own for bosses and named hunters, else the enemy's model name from the Souls Modding Wiki. People share one model and show as
  "Hunter or townsperson".
- Other players are never shown.

The reader only reads the game's memory. It changes nothing in the game and adds no code hooks, so the native code does not need a rebuild for it.

## Sources

- Reading game memory, and the player's place in it: `src/runtime_atlas.c`, ported from [Hunter's Atlas](https://github.com/MikeTat1988/HuntersAtlas)
- Characters, health, handles, tables and texts: `gpu/bbnet20/bbsc/core/bloodborne_re.cpp` in this repository
- Columns of NpcParam and ItemLotParam: [Paramdex](https://github.com/soulsmods/Paramdex) and [soulstruct](https://github.com/Grimrukh/soulstruct)
- Item lots: [Souls Modding Wiki, ItemLotParam](https://soulsmodding.wikidot.com/param:itemlotparam)
- Enemy model names: [Souls Modding Wiki, Bloodborne characters](https://soulsmodding.com/doku.php?id=bb-refmat:character-list)
