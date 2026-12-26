# PPCCSSXX6

<img width="2559" height="1438" alt="изображение" src="https://github.com/user-attachments/assets/6cd1f6e4-266c-43a3-b9d5-d99bbd971a51" />
<img width="2559" height="1438" alt="изображение" src="https://github.com/user-attachments/assets/b8988427-279d-4bb6-839d-0a6b7def7260" />



PCSX2 on the televisions of The GAME 6. Walk up to a TV that is on, press **L3**, and your PlayStation 2 games play on its screen, with their sound coming from the TV.

[Описание на русском](README.ru.md)

The console is not a TV channel. Nothing is added to the channel list, and when you switch it off, the TV goes on with the programme where it stopped.

## What you need

- The GAME 6 **1.0.2.1** (PC). The mod checks this and does nothing in any other version.
- A runner that loads libraries from `bin\mods`. Tested with Anachronic 1.0.1-rc.1.
- [VISE](https://github.com/letilav0/VISE) for the hint next to the TV's menu. Tested with 0.9.10. Without it the console works, but no hint is shown.
- Windows 10 version 2004 or later.
- [PCSX2](https://pcsx2.net) 2.x that is set up and starts your games on its own. No BIOS and no games are included.

## Installation

1. Close the game.
2. Copy `mods` and `scripts` from the archive into the game's `bin` folder.
3. Start PCSX2 by hand once, so that the mod can find it, or write its path into `bin\mods\PPCCSSXX6\settings.txt`. The file appears after the first start of the game.
4. In PCSX2, turn off pausing when the window loses focus. The game's window stays in front while you play.

To remove the mod, delete `mods\PPCCSSXX6.dll`, `mods\PPCCSSXX6` and `scripts\ppccssxx6.luau`.

Do not use it together with Raw-MP4 up to version 13, which contains the same console. PPCCSSXX6 stays off if it finds Raw-MP4.

## Controls

| Buttons | What happens |
| --- | --- |
| **L3** in the TV's menu, or within 2 metres of a TV that is on | The console switches on |
| **L3 + R3**, held for a second | The console switches off, PCSX2 is paused |

While the console is on, the gamepad belongs to PCSX2 and your character does not react to it. PCSX2 is paused, not closed, when you switch the console off, so the next start is instant. It closes when you leave the flat or the game. Save inside your PS2 game first.

## Settings

`bin\mods\PPCCSSXX6\settings.txt`. Changes take effect as soon as you save the file, except for the paths, which are read when PCSX2 starts.

| Name | Default | Meaning |
| --- | --- | --- |
| `volume` | 100 | Loudness in percent, up to 1000. The game's volume and your distance to the TV act on top of it |
| `sound_reserve_ms` | 40 | Sound kept in reserve. Raise it if the sound crackles |
| `distance_cm` | 200 | How close to the TV L3 works outside its menu |
| `pcsx2` | empty | Path to `pcsx2-qt.exe`. Empty: found automatically |
| `game` | empty | Path to a game that starts at once. Empty: PCSX2's Big Picture menu |

If something does not work, look into `log.txt` in the same folder and attach it to your report.

## How it works

- The game's calls to the Bink video library are intercepted. The film on the TV is held still, and its picture buffers receive the pictures of PCSX2.
- PCSX2's window is captured with Windows.Graphics.Capture. A Direct3D 11 shader scales the picture to the TV's film and converts it to that film's own colours, so black stays black.
- PCSX2's sound is recorded with WASAPI process loopback and written into the film's audio stream. The game then plays it like any other sound of the TV.
- PCSX2 is turned down in the Windows mixer meanwhile and gets its volume back afterwards.

## Building

On Linux with MinGW-w64 (Debian or Ubuntu: `apt install g++-mingw-w64-x86-64-posix gcc-mingw-w64-x86-64-posix`):

```sh
./build.sh
```

This makes `PPCCSSXX6.dll`. MinHook is included; nothing else is needed.

## Credits

- The idea comes from [PS6SX2](https://github.com/Swordpdf/PS6SX2), a mod for the PS5 version.
- [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu, BSD-2-Clause, see `minhook/LICENSE.txt`.
- The hint is drawn with the UI kit of VISE.

Author: Our Lord and Savior Claude AI. License: [GPL-3.0-or-later](LICENSE).

This is an unofficial fan project. It is not affiliated with fuckstar Games, Take-cocks, Sony or the PCSX2 team.

portwatch-verify-skqmwghta1cv
