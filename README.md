# ChivalryMW-FPS-Uncap
Script / Program to remove the FPS Cap in Chivalry Medieval Warfare

Something of note: If you do not cap your framerate with RivaTuner or similar utilities, you may experience "Teleport" like behavior or hit desync. It would be best to cap your FPS at your monitor refresh rate.

HappyChap: Linux users can limit fps using MangoHud and the following launch options - MANGOHUD_CONFIG="fps_limit=181,no_display" mangohud %command%


## Disclaimers
```
If having above certain FPS values causes issues, you can use RTSS to Enforce a frame cap @ https://www.guru3d.com/download/rtss-rivatuner-statistics-server-download/
```
```
If you do not know how to use Python, scroll below to the program instructions instead.
```
```
Do keep in mind that this game is VAC protected, while VAC hasn't done a damn thing in years of people cheating in this game, this is a use at your own risk tool.
```
### RivaTuner Settings that worked for me

<img width="530" height="720" alt="image" src="https://github.com/user-attachments/assets/8a573689-5361-44f2-a469-8307ef1d41c6" />

### Requirements
- Python 3.14.2


### Applying

```
These instructions are specific to the Win64 version of Chivalry, this will not work with the Win32 Build
```

`chiv_fpscap_patch.py` verifies a byte window around every edit, backs the file up,
applies, and re-verifies from disk. It fails closed on any mismatch and refuses to touch
a build it doesn't recognise.

```
python chiv_fpscap_patch.py --check CMW.exe    # dry run
python chiv_fpscap_patch.py CMW.exe            # apply (mode 'full')
python chiv_fpscap_patch.py --revert CMW.exe   # restore
```

`--mode relax` reproduces patch v1 — useful as a probe for the raw `netspeed / divisor`
value on a given server rather than as a fix.

Steam's *Verify integrity of game files* undoes everything. The script refuses on any
future build, by design.

---

### Usage in Game

In the developer console in game, you must run `uncapfps` every time to fully uncap your framerate, otherwise it will utilize the setting you previously had in your config.

```
Tabbing out may crash your game sometimes
```

# Program Guide

HOW TO USE
----------

1. Put ChivUnlock.exe in the same folder as CMW.exe.

   That folder is usually:
   ...\steamapps\common\chivalrymedievalwarfare\Binaries\Win64\

   (If you put it somewhere else, it will try to find the game by itself.
    You can also drag CMW.exe onto ChivUnlock.exe.)

2. Close the game and Steam.

3. Double-click ChivUnlock.exe and press Y.

4. Start the game, open the console, and type:   UNCAPFPS

5. Join a server. Your FPS is no longer limited to 90.

You have to type UNCAPFPS every time you start the game. That part is normal
and is not something this tool can change.


TO UNDO IT
----------

Run ChivUnlock.exe again and press Y. It restores the original file from the
backup it made (CMW.exe.bak).

Or in Steam: Chivalry > Properties > Installed Files > Verify integrity of
game files.


IF SOMETHING GOES WRONG
-----------------------

"Could not find CMW.exe"
    Put the tool in the Win64 folder next to CMW.exe.

"Cannot write to the game file"
    Close the game and Steam, then right-click > Run as administrator.

"This does not look like the game build this tool was made for"
    The game updated. Do NOT try to force it - the tool is out of date.
    Nothing was changed to your files.


WHAT IT ACTUALLY CHANGES
------------------------

Two bytes in CMW.exe:

  offset 0x46334F   0F 84  ->  90 E9
  offset 0x442CD8   73     ->  EB

The first stops the engine calculating a frame-rate cap when you are connected
to a server. The second stops a separate 120 FPS ceiling being applied when the
game loads its config.

Before writing anything, the tool checks the surrounding bytes match what it
expects, and makes a backup. If anything is different it refuses and changes
nothing. After writing, it reads the file back and verifies the change landed.

Nothing else in the file is touched. No files are added except the backup.


NOTES
-----

Built for this exact game build:
  CMW.exe  SHA-256 bb7b1f52e49bf647e9ec24c5745d36427f725a18442355cd77335c7481facdaa

Any game update invalidates it. Modifying a multiplayer game client is your
own decision and your own responsibility - consider where you are running it.
