# libsonne

A shared library that manipulates a running app's memory and hooks raylib functions. It can be used in two ways: injected at runtime (root) or merged into the game main library.

## What it does

- Scans process memory for `PI(π)` and replaces it with `0` (see `Main.cpp#inspectThread`)
- Hooks raylib functions (see `Hook.cpp`)

- Draws a memory scanner over the game, in its `eglSwapBuffers` (see `include/Overlay.hpp`)

## Overlay

The overlay is drawn with [VulkUI](https://github.com/trindadedev13/VulkUI), a submodule:

```sh
git submodule update --init
```

VulkUI draws with Vulkan, in a thread of its own, to an `AImageReader`; each image is then put over the game with OpenGL ES (see `src/VulkUI/Overlay.cpp`). Drag the panel by its title to move it. A tap on a value opens the keypad, in a window of its own.

The addresses found and the saved ones show the value that they have now. "Edit" writes another one, as any type (Int8 to Int64, UInt8 to UInt64, Float or Double). The box of a saved one freezes its value.

The previous one, with ImGui, is still there. Every script that builds accepts it:

```sh
SONNE_UI=imgui ./external.sh
```

## App (root)

`apk.sh` builds an app, with [vapk](https://github.com/trindadedev13/vapk), that works as Cheat Engine: it lists the apps that are running, attaches to the one that you choose, and scans and edits its memory. Nothing is put in the game, and it does not have to be restarted.

```sh
./apk.sh
```

The output is `app/.build/signed.apk`. The button at the top right floats the scanner over the game; frozen values need it, because Android stops the apps that are not seen.

Only a small program of the app runs as root (see `app/src/Helper.cpp`): it reads and writes the memory for the app.

## External mode (root)

`external.sh` starts the app and inject `libsonne.so` into the app's process.

```sh
./external.sh
```

## Merge mode (requires APK modification)

`merge.sh` builds `libsonne.so` and merges it with the target lib (default: `libmain.so`).

```sh
./merge.sh
```

The output is `./.merged/libmain.so` (libsonne + libmain). Replace the original lib in the game APK with it, then rebuild and sign the APK.

Read the script before running it to see exactly how the merge works and which options you can change.