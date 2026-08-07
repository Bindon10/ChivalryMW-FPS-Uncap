# ChivalryMW-FPS-Uncap

Chivalry: Medieval Warfare limits your frame rate, and it ignores the setting that is
supposed to control it. This tool fixes that so you can pick your own number.

**Download `ChivUnlock.exe`, run it, answer two questions, done.**

---

## Read this bit first

**This version works differently from the old one.** The old tool switched the game's frame
limiter *off* and you had to type `UNCAPFPS` in the console every session. That caused
teleporting and packet loss for a lot of people, and it needed RivaTuner to become usable
again.

This version leaves the limiter **on** and just raises its ceiling. You choose a number,
the game sticks to it.

What that means for you:

- **Do not type `UNCAPFPS` any more.** It switches the limiter off and brings back the
  teleporting. If you have it on a keybind or in an autoexec, remove it. The tool will warn
  you if it spots one.
- **You do not need RivaTuner.** If you set up a Chivalry limit in RivaTuner, MSI Afterburner,
  the NVIDIA Control Panel or AMD Adrenalin, remove it. Two limiters fighting each other
  causes stutter.
- **Already used the old version? Just run this one.** You do not need to undo anything
  first. It recognises the old changes and reverses them for you.

**Before you start:**

- This is for the **Win64** version of the game. It will not work on the 32-bit build.
- **Run the game once first** if you have never launched it. The tool needs the settings file
  the game creates on first run.
- This game has VAC. VAC has not acted on this game in years, but modifying a multiplayer
  game client is your decision and your risk.

---

# How to use it

## Step by step

**1. Put `ChivUnlock.exe` next to `CMW.exe`.**

That folder is normally:

```
...\steamapps\common\chivalrymedievalwarfare\Binaries\Win64\
```

If you put it somewhere else it will go looking for the game on its own. You can also drag
`CMW.exe` onto `ChivUnlock.exe`.

**2. Close the game.** Close Steam too if you hit an error later.

**3. Double-click `ChivUnlock.exe`.**

It will show you what it found and then ask for your FPS limit:

```
FPS limit [165]:
```

The number in brackets is your monitor's refresh rate. **Press Enter to accept it**, or type
a different number and press Enter.

**4. Press `Y` to confirm.**

**5. Start the game.** That is it. No console command, nothing to type each session.

## What number should I pick?

Your monitor's refresh rate is the sensible default, which is why it is offered. There is no
benefit to a limit higher than your monitor can display.

If you want to override it anyway, somewhere between 144 and 200 is the safe range. Going
much higher starts causing the same movement problems the old method had.

## Changing the number later

Run `ChivUnlock.exe` again and type a different number. It will notice the game file is
already done and only update the setting.

## Undoing it

Easiest way, works always:

> Steam → right-click Chivalry → Properties → Installed Files → **Verify integrity of game
> files**

That puts the original game file back. Your FPS setting stays as it is, which is harmless —
the game will simply ignore anything above 120 again.

If you are comfortable with a command prompt, `ChivUnlock.exe --restore` does the same thing
to the game file.

---

## If something goes wrong

The tool tells you exactly what it did and did not change. It never leaves a half-finished
job — if it cannot do something, it puts everything back and says so.

**"Could not find CMW.exe"**
Put the tool in the `Binaries\Win64` folder, next to `CMW.exe`.

**"Could not find your game settings file"**
Launch the game once and quit. That creates the file. Then run the tool again.

**"Cannot write to the game file"**
The game or Steam still has it open. Close both and try again.

**"Could not write the backup"**
Windows is blocking writes to the game folder. Right-click the tool → Run as administrator.

**"This does not look like the game build this tool was made for"**
The game got an update. **Do not try to force it.** The tool is out of date and it has
changed nothing. Wait for an updated version.

**"Your settings file did not take the change"**
Something else has the file open, or it is locked. Close the game and Steam and try again.

If you would rather just set it by hand, open:

```
Documents\My Games\Chivalry Medieval Warfare\UDKGame\Config\UDKEngine.ini
```

and under the `[Engine.Engine]` heading set:

```ini
bSmoothFrameRate=TRUE
MinSmoothedFrameRate=22
MaxSmoothedFrameRate=165
```

> **Careful here.** Those three lines appear **twice** in that file. The second copy, about
> 350 lines further down under `[UnrealEd.EditorEngine]`, belongs to the map editor and ships
> with `bSmoothFrameRate=FALSE`. Editing that one does nothing at all and looks exactly like
> the patch failed. Make sure you are under `[Engine.Engine]`.
>
> It is also the copy in your **Documents** folder, not the one in the game's install folder.

**Marked read-only?**
Some guides tell you to set `UDKEngine.ini` to read-only so the game stops overwriting your
settings. That is fine — the tool clears the flag while it writes and **puts it back
afterwards**. You do not need to change anything.

---

## What it actually changes

Four bytes in `CMW.exe`, and three lines in your settings file. Nothing else, and no new
files except the two backups it makes.

In the game file:

| What | Why |
|---|---|
| `0x442CD8`  `73` → `EB` | Stops the game forcing your FPS setting down to 120 when it loads |
| `0xC24FB6`  `76` → `EB` | Stops a second, separate 120 limit inside the frame limiter itself |
| `0x46334F`  `90 E9` → `0F 84` | Puts the frame limiter back (undoes the old version's change) |
| `0x46343E`  `EB` → `7F` | Puts the network rate limit back |

The last two only apply if you used the old tool. Two separate 120 limits is the reason the
old version had to switch the limiter off entirely — it only knew about the first one, and
with the second still in place a limit above 120 was impossible.

In `Documents\My Games\Chivalry Medieval Warfare\UDKGame\Config\UDKEngine.ini`, under the
`[Engine.Engine]` heading:

```ini
bSmoothFrameRate=TRUE
MinSmoothedFrameRate=22
MaxSmoothedFrameRate=<your number>
```

Before writing anything it checks the surrounding bytes are exactly what it expects. If
anything is off, it refuses and changes nothing. After writing, it reads both files back to
confirm the changes actually landed.

Backups: `CMW.exe.bak` and `UDKEngine.ini.bak`, both next to the originals.

---

## Built for this game build

The stock file this was built against:

```
CMW.exe  bb7b1f52e49bf647e9ec24c5745d36427f725a18442355cd77335c7481facdaa
```

`ChivUnlock.exe` cannot simply compare that fingerprint, because a file it has already
patched has a different one. So it does something better: it puts all four of its own edits
back in memory, and fingerprints *that*. If your game file is stock — or stock plus this
tool's own changes, in any combination — the reconstruction matches exactly. Anything else
does not.

That means it checks the **whole file**, not just the parts it edits. If another mod, a bad
download, or file corruption has changed a byte anywhere in `CMW.exe`, it stops and tells
you, and changes nothing. You will see one of these near the top of its output:

```
Verified: apart from this tool's own changes, the game file is stock.
```

```
This game file has changes in it that did not come from this tool.
```

If you know exactly why your file differs and want to continue regardless, run it from a
command prompt with `--allow-modified`. If you do not know why, don't — verify your game
files in Steam first.

A game update also trips this, along with the other checks, and the tool refuses. That is
deliberate — a refusal is much better than a corrupted game file.

Steam's *Verify integrity of game files* undoes everything at any time.