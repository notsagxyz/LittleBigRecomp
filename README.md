<p align="center">
  <img src="docs/banner.png" alt="LittleBigRecomp: LittleBigPlanet for PSP, running natively on Android" width="100%">
</p>

<p align="center">
  <b>Play the PSP version of LittleBigPlanet on your Android phone, at 60 fps, without an emulator.</b>
</p>

<p align="center">
  <img alt="Android" src="https://img.shields.io/badge/Android-arm64-3f8a5b?style=flat-square">
  <img alt="60 fps" src="https://img.shields.io/badge/60_fps-yes-8a5bd1?style=flat-square">
  <img alt="Status" src="https://img.shields.io/badge/status-in_development-d9902c?style=flat-square">
</p>

> [!IMPORTANT]
> The game itself is not included. You need your own copy of **LittleBigPlanet (USA)** for PSP as an ISO
> file. The app asks you for it the first time you open it.

## What is this?

LittleBigRecomp turns the PSP game into a real Android app.

Most people play PSP games on their phone with an emulator: a program that pretends to be a PSP and runs
the game inside it, all the time, while you play. That works, but it costs a lot of power, and the game
can't do anything the original console couldn't.

This project takes a different route. The game's code was translated, once, into code your phone
understands directly, the same way a game made for Android would be. There is no PSP being imitated
in the background. The result runs smoother, and lets us go past what the PSP could do.

## What's different from the original

- **60 frames per second.** The PSP version runs at 30. Here it runs at twice that, and the physics
  were adjusted so jumps, springs and moving platforms behave just like they did.
- **Sharper picture.** The game can be drawn at up to 4 times the PSP's resolution, so it looks clean on
  a modern phone screen.
- **Plays the way you like.** Touch controls on screen, or any Bluetooth or USB controller.
- **Your saves stay on your phone**, in a folder laid out like a PSP memory card.

## How far along is it?

The game boots, the menus, videos, music, sound effects and the tutorial all work, and you can play
through levels. Right now we're going level by level, fixing whatever doesn't behave like the original.

Coming next:

- A launcher with settings for resolution, frame rate and textures.
- A ready-to-install APK in *Releases*.
- A PC version (one exists today, but only as a tool for development).

## How to play

1. Download the APK from *Releases* (once the first version is published).
2. Install it on an Android phone. It needs a 64-bit phone with Vulkan support, which covers most phones
   from the last several years.
3. Open it and pick your **LittleBigPlanet (USA)** ISO file.
4. The first time, the app prepares the game from your ISO. It takes a minute or two; after that it
   starts right away.

## Why do I need my own copy?

Because this project only contains the code we wrote. It doesn't include, and will never include, any
part of the game: no graphics, no music, no levels. Everything comes from the copy you own, and stays on
your device.

---

## For developers

<details>
<summary>How it works, and how to build it</summary>

### How it works

The PSP's executable (about 15,000 functions of MIPS code) is translated into C by
`psprecomp` and compiled for ARM64. On Android this happens on the phone itself, the first time the app
runs: the APK carries the recompiler and a copy of Clang, never any game code. A runtime written for this
project provides what the PSP's hardware and system used to:

| On the PSP | Here |
|---|---|
| MIPS Allegrex CPU | Recompiled C, compiled to native ARM64 |
| GE graphics chip | Display lists translated to Vulkan |
| SAS, ATRAC3+ and Bink audio/video | Custom SAS mixer, FFmpeg for ATRAC3+ and Bink, SDL3 for output |
| PSP kernel | Threads, timers, files and save data reimplemented (HLE) |

### Building

You'll need CMake, Ninja, Clang (LLVM-MinGW on Windows), Rust, Perl, the Android SDK and NDK, and the
Vulkan SDK. The scripts in `tools/` fetch SDL3 and build FFmpeg.

```sh
# 1. Extract and decrypt the game executable from your ISO
perl tools/isols.pl "<your ISO>" iso_out PSP_GAME/SYSDIR/EBOOT.BIN
perl tools/decrypt_eboot.pl iso_out/EBOOT.BIN keys/keys.txt eboot.elf   # you provide the keys file

# 2. Recompile it to C (writes generated/, which is never committed)
cd psprecomp && cargo run --release -- ../eboot.elf ../generated && cd ..

# 3. PC build, for development
cmake -S runtime -B build/pc -G Ninja
cmake --build build/pc
build/pc/lbp_runtime.exe --iso "<your ISO>"

# 4. Android APK (written to build/LBP-Port.apk). It has no game code: it needs Clang for Android first,
#    built once with tools/build_llvm_android.sh (takes a while)
sh tools/build_llvm_android.sh
sh tools/build_apk.sh
```

### Repository layout

```
psprecomp/   MIPS to C recompiler (Rust)
runtime/     C++ runtime: system, graphics, audio, input, launcher
android/     Android app project
tools/       Scripts to inspect the ISO and build the project
notes/       Technical notes, in Spanish
```

### Rules

- No game files, and nothing generated from them, ever go into the repo (see `.gitignore`).
- [PPSSPP](https://github.com/hrydgard/ppsspp) is used only as a reference for how the PSP works.
  None of its code is copied or included.

</details>

## Legal

LittleBigRecomp is a non-commercial fan project. It is not affiliated with or endorsed by Sony
Interactive Entertainment or Media Molecule. *LittleBigPlanet* and *PlayStation Portable* are trademarks of
their respective owners. This project does not distribute the game or any part of it.

The Sackboy image in the banner belongs to Sony Interactive Entertainment and is used only for
illustration. It will be removed on request.
