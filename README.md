# ChivalryMW-FPS-Uncap
Script to remove the FPS Cap in Chivalry Medieval Warfare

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