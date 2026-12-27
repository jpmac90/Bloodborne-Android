# Enemy stats next to the mini map

A modified version of Bloodborne-Android 2.5.2 (changed December 25 to 27, 2026), GPL-3.0-or-later like the original.
Based on bbport by deadinside28 — https://github.com/deadinside28/bloodborne_pc

When you lock on to an enemy, a panel under the Hunter's Atlas mini map shows its name, live health, how much damage gets through by
kind, poison resistances, live poise and super armor, and item drops with their chances, down to a blood gem's likely effects. If
there is no room under the map, the panel goes beside it. It also works with the map turned off. The settings are in
**Menu > Hunter's Atlas > Enemy stats**.

**New in 1.5.1:** the panel showed whoever the hunter turned to, such as the Doll, and not who was locked on to. It now reads the game's
lock-on manager: the panel is up only while you are locked on, and shows that target.

**New in 1.5.0:** this is now the same panel as the Enemy Stats plugin for bbhost on the PC, compiled from the same source
(`src/enemy`). Lock-on needs no setup any more.

## Get an APK

The files are for version **2.5.2**. The build takes everything it does not change from the released 2.5.2 APK.

**On GitHub (nothing to install):**

1. Fork https://github.com/ducvd89/Bloodborne-Android.
2. In your fork: **Add file > Upload files**. Drag in everything inside the `files` folder, and commit to `main`.
   Check that `.github/workflows/enemy-stats-apk.yml` arrived: some file managers hide folders that start with a dot.
   If the fork has version 1.0 of this panel, delete `src/runtime_enemy.c`, `tests/test_enemy.c` and `EnemyNames.java` (in
   `tools/android/frontend/src/com/ducvd89/bloodborne`): they are replaced and the build stops on them.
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

## What the numbers are

- **Health** is live.
- **Damage taken** is how much of a hit gets through, for a hit as strong as **Your attack** (300 unless you change it). Gold is what hurts
  the enemy most, dim is what it shrugs off. Area, dungeon and New Game+ scaling is included.
- **Resistance** is how much buildup it takes to poison the enemy: lower is easier.
- **Poise** is live: hits take from it and it fills up again. **Super armor** is what the enemy's current move adds on top. The game keeps one
  number for both; what the enemy's own data gives it is counted as poise and the rest as super armor. "Broken" means it has none left.
  Poise may not be the only thing that decides a stagger.
- **Spoils**: chances with your Discovery now. "once" drops a single time, "taken" means you have it.
- **Under a blood gem**: its likeliest shape and effects. In a chalice dungeon the odds count its rites; `~` marks a rough figure elsewhere.
- **Names** are the game's own for bosses and named hunters, else the enemy's model name from the Souls Modding Wiki.

## If something is wrong

Send **Menu > Report a problem**: the lines that start with `Enemy:` in `android-game.log` say what was found. The `lock-on` ones say
whether the game had you locked on, and to whom.

## How it works

`src/enemy/enemy_stats.cpp` and its headers are the plugin. `src/enemy/host.cpp` gives it what bbhost gives it on the PC: it reads the game's
memory on a thread of its own, through a pipe, so a bad address is an error and never a crash. It writes nothing to the game and hooks
nothing. The finished drawing goes to the app in `enemy.shm`; the app tells it the room the panel has in `enemy-panel.txt`.

Poise, table and flag addresses are those bbhost documents for game version 1.09. The lock-on switch is bbhost's as well; the list of lock-on
points next to it is laid out as Smithbox documents it for the engine's other games, and checked as it is read.

## Tested

- The host against a pretend game laid out in memory as 1.09 is: what it draws is, triangle by triangle, what the PC plugin draws from the same data.
  With memory-error checking, and as ARM64 code in an emulator.
- The app's reader and the panel's place at 14,400 combinations of screen, density, size and mini map.
- **Not tested: a real phone with the real game.**

## Sources

- bbhost, https://github.com/droogie/bbhost (GPL-3.0-or-later): the addresses above; its plugin headers are in `third_party/bbhost`
- Smithbox, https://github.com/vawser/Smithbox: the lock-on manager in Dark Souls 3, Sekiro and Elden Ring
- Bloodborne-Android, https://github.com/ducvd89/Bloodborne-Android, and Hunter's Atlas: the mini map this sits next to
- BBCalc by praske; "Damage Calculation" and "Tomb Prospector Research", https://www.bloodborne-wiki.com: defenses, damage, gem shapes
- Hex Research Central (Tomb Prospectors): gem recipes and odds
- Paramdex, https://github.com/soulsmods/Paramdex, and soulstruct: what the parameter fields mean
- Souls Modding Wiki: enemy names
