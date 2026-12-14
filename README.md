# libsonne

A shared library that manipulates a running app's memory and hooks raylib functions. It can be used in two ways: injected at runtime (root) or merged into the game main library.

## What it does

- Scans process memory for `PI(π)` and replaces it with `0` (see `Main.cpp#inspectThread`)
- Hooks raylib functions (see `Hook.cpp`)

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