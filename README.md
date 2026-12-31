# Sonne

A memory scanner for Android, as Cheat Engine: it lists the apps that are running, attaches to the one that you choose, and scans and edits its memory. Nothing is put in the game, and it does not have to be restarted. It needs root.

## Build

With [vapk](https://github.com/trindadedev13/vapk), a JDK, `d8`, and `ANDROID_NDK_HOME` and `ANDROID_HOME`:

```sh
git submodule update --init
./apk.sh
```

The output is `.build/signed.apk`, for arm64 and Android 10 or later.

## How to use

A tap on a process opens its app, with the scanner floating over it: Android asks once to allow that. Drag the panel by its title to move it. A tap on a value opens the keypad, in a window of its own.

- **Scan** looks for a value, as any type (Int8 to Int64, UInt8 to UInt64, Float or Double). Change it in the game, and filter what was found.
- **Results** and **Saved** show the value that each address has now. "Edit" writes another one. The box of a saved one freezes its value.
- **Fixed** looks for pointers that lead to a saved address from a library of the game, which is the same each time that it runs. Run the game again and filter them to know the right ones. They are kept in a file, one for each app.

## How it works

There are two programs in the apk, that talk through a pipe:

```
libsonneapp.so      the windows and the scanner, as any app
      | pipe
libsonnehelper.so   as root, with su: lists the processes, reads and writes
      | /proc/<pid>/mem
    the game
```

| | |
| --- | --- |
| `src/Main.cpp` | The windows |
| `src/App/` | The first screen, the list of apps, and the side of the app of the pipe |
| `src/Helper/` | What runs as root, and the protocol of the pipe |
| `src/VulkUI/` | The panel and the keypad, with [VulkUI](https://github.com/trindadedev13/VulkUI) |
| `src/Scanner.cpp`, `src/PointerScan.cpp`, `src/Process.cpp` | The scanner, without any UI |
