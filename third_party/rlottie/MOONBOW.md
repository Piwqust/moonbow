# rlottie in Moonbow

The Lottie renderer Telegram draws its animated stickers with: https://github.com/TelegramMessenger/rlottie at
commit `67f103bc8b625f2a4a9e94f1d8c7bd84c5a08d1d`, under the GNU LGPL 2.1 or later ([COPYING](COPYING), [licenses](licenses)).
`tools/build-rlottie.bat` compiles it into a static library.

Changed for Moonbow:

- `LOT_STATIC` in `rlottie.h`, `rlottiecommon.h` and `stb_image.cpp`: no DLL export.
- `src/lottie/lottieparser.cpp`: opens no image files when no folder is given, so a name in the JSON never reaches the disk or
  a network share. Moonbow puts the images beside an animation into the JSON itself (`src/anim/Unpack.cpp`).
- `src/vector/vdrawhelper_sse2.cpp`: one vector cast MSVC does not take, written as the same instruction without it.
- Damaged files, found with mutated stickers: a string that isn't one reads as empty, a file that stops making sense is refused
  (`lottieparser.cpp`), keyframes and a plain value in one property don't share memory (`lottiemodel.h`), at most 1000 copies in a
  repeater, coordinates end at 32000 and a path with too many points counts as drawn (`vraster.cpp`).
- `src/vector/config.h` written by hand.
- Left out: the CMake and Meson files, the C binding, the ARM code, the examples and tests.
