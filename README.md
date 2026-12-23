# ChivalryMW-FPS-Uncap

Chivalry limits your frame rate, and it ignores the setting that is supposed to control it.
This tool fixes that so you can pick your own number.

Works on **both games**:

- Chivalry: Medieval Warfare (`CMW.exe`)
- Chivalry: Deadliest Warrior (`CDW.exe`)

**Download `ChivUnlock.exe`, run it, pick a game from the menu, done.**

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

### Deadliest Warrior players — the `-1` trick has to go

If you got past the 120 cap with `MinSmoothedFrameRate=120` and `MaxSmoothedFrameRate=-1`,
that works by making the game compute a *negative* frame rate, which switches the limiter off
entirely. It is the same unpaced game loop as `UNCAPFPS`, with the same teleporting and packet
loss — just reached a different way.

The tool replaces those values with a real number. **If you put `-1` back afterwards, the
patch stops doing anything** — a negative rate switches the limiter off again no matter what
the game file says.

**Before you start:**

- This is for the **Win64** version. It will not work on the 32-bit build.
- **Run the game once first** if you have never launched it. The tool needs the settings file
  the game creates on first run. Each game has its own.
- These games have VAC. VAC has not acted on Chivalry in years, but modifying a multiplayer
  game client is your decision and your risk.

---

# How to use it

**1. Put `ChivUnlock.exe` in your Chivalry folder.** Anywhere sensible works — it goes looking
for both games on its own. The usual spots are:

```
...\steamapps\common\chivalrymedievalwarfare\Binaries\Win64\
...\steamapps\common\chivalrymedievalwarfare\CDW\Binaries\Win64\
```

**2. Close the game.** Close Steam too if you hit an error later.

**3. Double-click `ChivUnlock.exe`.** You get a menu:

```
Chivalry - FPS limit fix  v2.3
Medieval Warfare and Deadliest Warrior
=======================================

  [1] Patch Chivalry: Medieval Warfare    already patched
  [2] Patch Chivalry: Deadliest Warrior
  [3] Undo  Chivalry: Medieval Warfare
  [4] Undo  Chivalry: Deadliest Warrior   nothing to undo

  [0] Quit

Choose:
```

The note on the right tells you where each game stands — `not installed`, `already patched`,
or `nothing to undo`. **Nothing is changed until you pick something**, and picking one game
never touches the other.

**4. Pick a game, then enter your FPS limit.**

```
FPS limit [165]:
```

The number in brackets is your monitor's refresh rate. Press Enter to accept it, or type a
different number.

**5. Press `Y` to confirm.** You come back to the menu afterwards, so you can do the other
game too, or press `0` to quit.

**6. Start the game.** No console command, nothing to type each session.

## What number should I pick?

Your monitor's refresh rate is the sensible default, which is why it is offered. There is no
benefit to a limit higher than your monitor can display.

If you want to override it anyway, somewhere between 144 and 200 is the safe range. Going
much higher starts causing the same movement problems the old method had.

You can set a different number for each game.

## Changing the number later

Run it again and pick the same game. It will notice the game file is already done and only
update the setting.

## Undoing it

Run it again and pick **[3]** or **[4]**.

That puts the game file back exactly as it shipped. It does not need the backup to do it — it
knows what the original bytes were — so it still works if you deleted the `.bak` or never had
one.

Your FPS setting is left alone, which is harmless: without the patch the game simply ignores
anything above 120 again.

Steam's *Verify integrity of game files* also works, and always will.

---

## Still capped below your number?

Before it changes anything, the tool looks for things outside the game that can cap your
frame rate on their own, lists any it finds, and asks before carrying on:

- RivaTuner (installed or running)
- Bandicam, Dxtory, Fraps, Lossless Scaling or Special K running
- **NVIDIA** *Max Frame Rate* or forced *Vertical sync*, in the game's profile or globally
- **AMD** *Radeon Chill*, *Frame Rate Target Control* or *Wait for Vertical Refresh* set to
  Always On (global settings)
- **Intel** frame rate limiter or forced VSync, in the game's profile or globally
- Windows *Graphics settings* running the game on the power-saving GPU
- the PC running on battery or battery saver
- graphics wrappers next to the game (`d3d9.dll`, `dxgi.dll`, ...), a `dxvk.conf` frame
  limit or forced VSync, and the `DXVK_FRAME_RATE` environment variable
- on Linux, a MangoHud `fps_limit`
- VSync turned on in the game's own settings
- `UNCAPFPS` in a keybind or config file

AMD only lets other programs read its global settings, so if you still see a cap on a Radeon
card, check Chivalry's own game profile in Adrenalin for *Radeon Chill*, *Frame Rate Target
Control* and *Wait for Vertical Refresh*.

In exclusive fullscreen the game picks the display mode itself, so a driver that forces VSync
can hold you to that mode's refresh rate even if your desktop runs higher.

## If something goes wrong

The tool tells you exactly what it did and did not change. It never leaves a half-finished
job — if it cannot do something, it puts everything back and says so.

**"Could not find CMW.exe or CDW.exe"**
Put the tool in one of the `Binaries\Win64` folders listed above, or drag the game's `.exe`
onto it.

**A game shows as `not installed` but you have it**
Drag that game's `.exe` onto `ChivUnlock.exe` instead — that skips the menu and works on
whatever you dropped on it. This can happen if your Steam library is on another drive in an
unusual location.

**A game shows as `UNRECOGNISED BUILD`**
The game updated, or that file has been modified by something else. The tool refuses it. Do
not try to force it.

**"Could not find your game settings file"**
Launch that game once and quit. That creates the file. Then run the tool again.

**"Cannot write to the game file"**
The game or Steam still has it open. Close both and try again.

**"Could not write the backup"**
Windows is blocking writes to the game folder. Right-click the tool → Run as administrator.

**"This game file has changes in it that did not come from this tool"**
Something other than this tool has edited the game file. Verify your game files in Steam and
try again. Nothing was changed.

**"Your settings file did not take the change"**
Something else has the file open, or it is locked. Close the game and Steam and try again.

If you would rather just set it by hand, open the settings file for that game:

```
Medieval Warfare   Documents\My Games\Chivalry Medieval Warfare\UDKGame\Config\UDKEngine.ini
Deadliest Warrior  Documents\My Games\Chivalry Deadliest Warrior\CDWGame\Config\  (the *Engine.ini in there)
```

and under the `[Engine.Engine]` heading set:

```ini
bSmoothFrameRate=TRUE
MinSmoothedFrameRate=165
MaxSmoothedFrameRate=165
```

Set **both** numbers to your limit. With the minimum lower, the game limits you to your
recent *average* frame rate instead of the number you chose.

> **Careful here.** Those three lines appear **twice** in that file. The second copy, about
> 350 lines further down under `[UnrealEd.EditorEngine]`, belongs to the map editor and ships
> with `bSmoothFrameRate=FALSE`. Editing that one does nothing at all and looks exactly like
> the patch failed. Make sure you are under `[Engine.Engine]`.
>
> It is also the copy in your **Documents** folder, not the one in the game's install folder.

**Marked read-only?**
Some guides tell you to set the settings file to read-only so the game stops overwriting it.
That is fine — the tool clears the flag while it writes and **puts it back afterwards**. You
do not need to change anything.

---

## What it actually changes

A handful of bytes in the game file, and three lines in that game's settings file. Nothing
else, and no new files except the two backups it makes.

**Chivalry: Medieval Warfare** — four bytes in `CMW.exe`:

| What | Why |
|---|---|
| `0x442CD8`  `73` → `EB` | Stops the game forcing your FPS setting down to 120 when it loads |
| `0xC24FB6`  `76` → `EB` | Stops a second, separate 120 limit inside the frame limiter itself |
| `0x46334F`  `90 E9` → `0F 84` | Puts the frame limiter back (undoes the old version's change) |
| `0x46343E`  `EB` → `7F` | Puts the network rate limit back |

The last two only apply if you used the old tool. Two separate 120 limits is the reason the
old version had to switch the limiter off entirely — it only knew about the first one, and
with the second still in place a limit above 120 was impossible.

**Chivalry: Deadliest Warrior** — one byte in `CDW.exe`:

| What | Why |
|---|---|
| `0xC12E56`  `76` → `EB` | Stops the 120 limit inside the frame limiter |

That build never had the config-load limit, which is why one byte is enough — and why `-1` in
the ini appeared to work there but not in Medieval Warfare.

In the settings file, under `[Engine.Engine]`:

```ini
bSmoothFrameRate=TRUE
MinSmoothedFrameRate=<your number>
MaxSmoothedFrameRate=<your number>
```

Before writing anything it checks the surrounding bytes are exactly what it expects. If
anything is off, it refuses and changes nothing. After writing, it reads both files back to
confirm the changes actually landed.

Backups sit next to the originals: `CMW.exe.bak` / `CDW.exe.bak`, and `<name>.ini.bak`.

---

## Built for these game builds

The stock files this was built against:

```
CMW.exe  bb7b1f52e49bf647e9ec24c5745d36427f725a18442355cd77335c7481facdaa
CDW.exe  d27933af73d3d3d3af50ea527eee546cf833a7e7e2b3ec7f7541bc2e4e6a9f5c
```

`ChivUnlock.exe` cannot simply compare those fingerprints, because a file it has already
patched has a different one. So it does something better: it puts its own edits back in
memory, and fingerprints *that*. If your game file is stock — or stock plus this tool's own
changes, in any combination — the reconstruction matches exactly. Anything else does not.

That means it checks the **whole file**, not just the parts it edits. If another mod, a bad
download, or file corruption has changed a byte anywhere, it stops and tells you, and changes
nothing. You will see one of these:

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

---

## Command line

The menu only appears when you run it with no arguments. Give it a file and it does exactly
that and nothing else:

```
ChivUnlock.exe path\to\CMW.exe                 # patch that file
ChivUnlock.exe path\to\CDW.exe --fps 165 -y    # no prompts
ChivUnlock.exe path\to\CMW.exe --restore       # undo that file
```

| Flag | Meaning |
|---|---|
| `--fps <n>` | Set the limit without being asked. 30–1000. |
| `--ini <path>` | Use a specific settings file instead of looking for it. |
| `--restore` | Undo the game-file changes. |
| `--allow-modified` | Continue even if the game file has changes this tool did not make. |
| `-y` | Answer yes to confirmations. |
