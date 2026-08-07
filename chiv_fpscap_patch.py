#!/usr/bin/env python3
"""
Chivalry - CLIENT frame-rate cap patcher.

Client-side only. Server tick-rate work lives in tickmod_patch.py; this script
will refuse a server binary outright.

Supported clients (auto-detected by SHA-256):
    CMW.exe   Chivalry: Medieval Warfare
    CDW.exe   Chivalry: Deadliest Warrior


The client has TWO 120 ceilings, not one
----------------------------------------
This is the correction that matters. Removing only the first one leaves you
capped at 120 and looking at a number in an ini that the engine is ignoring.

  Ceiling A - config load.  EngineConfigValidate_ClampRates does
                  if (120.0f < MaxSmoothedFrameRate) MaxSmoothedFrameRate = 120.0f;
              so the ini value is destroyed before anything reads it.
              Present in CMW.  ABSENT in CDW - that build's validate function
              ends after its memsets, with no store to UEngine+0x700 anywhere.

  Ceiling B - frame pacer.  appUpdateTimeAndHandleMaxTickRate calls
              GetMaxTickRate through the engine vtable and then does
                  rate = Min(rate, 120.0f);
              before its `if (rate > 0)` gate. Present in BOTH builds.
              This one is independent of the ini entirely - it would clamp a
              value that arrived from any source.

Ceiling B is why 'uncapped' behaves the way it does rather than being
contradicted by it: that mode makes GetMaxTickRate return 0.0f, and 0 sails
through Min(0, 120) untouched and then fails the `> 0` gate, so no limiting
happens at all. The clamp only bites a *positive* rate - i.e. exactly the paced
case this script's default mode wants.


Where the client's cap actually comes from
------------------------------------------
UGameEngine::GetMaxTickRate ends with:

    super = UEngine::GetMaxTickRate(DeltaTime, bAllowFrameRateSmoothing);
    if (super == 0.0f) return netspeed_derived_value;
    return super;                                    // smoothing WINS

UEngine::GetMaxTickRate returns non-zero whenever bSmoothFrameRate is set, which
is the shipped default. So on a normal client the netspeed path never executes,
and your cap is Clamp(1/SmoothedDelta, MinSmoothedFrameRate, MaxSmoothedFrameRate)
- and then Ceiling B truncates whatever that produced to 120.

That gives three coherent outcomes, one per mode below. They are NOT cumulative -
pick one.


Modes
-----
  smoothed   (default, recommended)
             Removes BOTH ceilings. The engine's frame limiter stays ON and you
             choose the number in the ini. Frames stay paced by the engine's
             sleep+spin loop, on the game thread, which is what actually matters
             for move replication.

  netspeed   Removes Ceiling B and skips Clamp(netspeed/MoveRepSize, 10, 90) in
             the netdriver branch, so the cap becomes the raw netspeed-derived
             value. Requires bSmoothFrameRate=FALSE, otherwise the branch never
             runs - which is also why Ceiling A is left alone here. Mainly a
             probe for what that raw value is on a given server.

  uncapped   Bypasses the netdriver branch so its contribution stays 0.0f. With
             bSmoothFrameRate=FALSE the function then returns 0 and the pacer's
             `if (rate > 0)` gate skips ALL limiting. Ceiling B is left alone
             here because it is inert against 0.
             *** READ THE WARNING BELOW BEFORE USING THIS ***


Why 'uncapped' causes teleporting and packet loss
-------------------------------------------------
PlayerController::ReplicateMove runs once per rendered frame and allocates a
SavedMove each time. Moves only merge when CanCombineWith passes, which requires
matching acceleration - so while you are actively moving or turning, nothing
combines and every frame becomes a distinct unacknowledged move.

GetFreeMove (PlayerController.uc:3729) caps that list at 100. On overflow it does
not drop one move - it clears the ENTIRE unacknowledged history and nulls
PendingMove. ClientUpdatePosition then has nothing to replay against the server's
correction, so the next ClientAdjustPosition snaps your pawn with no
reconciliation. That is the teleport.

In-flight moves are roughly FPS x (RTT + 0.05s send interval), so the cap is hit
around 900 FPS at 60ms ping, 667 at 100ms, 500 at 150ms. Truly unpaced on modern
hardware you are well past that. The same un-combinable moves also inflate each
ServerMove RPC, which is the packet-loss half.

'smoothed' avoids all of this because the game loop stays paced.


Do NOT use the UNCAPFPS console command with 'smoothed'
-------------------------------------------------------
UNCAPFPS clears bit 0x100 at UEngine+0x3f8 - that is bSmoothFrameRate, the exact
flag 'smoothed' relies on. It turns the limiter off, which is the opposite of what
this mode does. If it is in an autoexec or bound to a key, remove it.


Ini settings, in the CLIENT's UDKEngine.ini under [Engine.Engine]
-----------------------------------------------------------------
  smoothed :  bSmoothFrameRate=TRUE
              MaxSmoothedFrameRate=<your number, e.g. 165>
              MinSmoothedFrameRate=22
  netspeed :  bSmoothFrameRate=FALSE
  uncapped :  bSmoothFrameRate=FALSE

Do not set the Smoothed values negative. CMW zeroes negatives at load; CDW does
not even do that.

Picking a number for 'smoothed': 144-200 is the sweet spot. Below ~200 the pacer
still sleeps rather than busy-spinning (it only sleeps when the wait exceeds 5ms),
it is an order of magnitude clear of the SavedMove cap even at bad ping, and it
leaves the smoothing filter - a 300-frame time constant - pinned at Max instead of
tracking a fluctuating framerate. A cap set right at your achievable framerate is
the least stable choice.


How sites are located
---------------------
Two mechanisms, both fail-closed:

  fixed     A hardcoded file offset plus an expected byte window. Used where the
            site was read directly out of a Ghidra listing for that exact build.

  signature A wildcarded byte pattern resolved against the file at patch time,
            required to match exactly once, with the RIP-relative float operand
            followed through the PE section table and required to read exactly
            00 00 F0 42 (120.0f). Used for Ceiling B, which has the same
            instruction shape in both builds at different addresses.

The signature path is strictly the stronger check of the two - it verifies the
constant being compared against, which a fixed offset never does. --check prints
the resolved VA so you can confirm it in a disassembler if you want to.

Usage
-----
    python chiv_fpscap_patch.py --check CMW.exe
    python chiv_fpscap_patch.py CMW.exe                    # 'smoothed'
    python chiv_fpscap_patch.py --mode uncapped CMW.exe
    python chiv_fpscap_patch.py --revert CMW.exe
    python chiv_fpscap_patch.py --targets

Switching modes is one command. Every site has a target state for the chosen
mode - patched if that mode claims it, original otherwise - so sites belonging
to another mode are reverted rather than left stacked. Stacking would not give
the union of two modes, it would give a fourth behaviour nobody reasoned about;
leaving netdriver-bypass applied while running 'smoothed' keeps GetMaxTickRate
returning 0, so the limiter never engages at all.

A read-only binary is handled rather than refused: the flag is cleared for the
write and put back afterwards.

Every edit is verified against a byte window before anything is written, the
original is backed up, and the result is re-verified from disk. Nothing is written
unless every selected site resolves and matches exactly, so a wrong or updated
build fails closed rather than corrupting the executable. The .bak is never
silently replaced - the first one taken is the pristine copy and it is kept.
"""

import argparse
import hashlib
import re
import shutil
import sys
from pathlib import Path

MODES = ("smoothed", "netspeed", "uncapped")
DEFAULT_MODE = "smoothed"

F120 = b"\x00\x00\xf0\x42"          # 120.0f, little-endian IEEE-754 single

SERVER_HASHES = {
    "561540d30cba8277ef876d978b56eb8f3f9b872d7c323f42f84c2fbfc62ea358":
        "CMW dedicated server (UDK.exe)",
    "31e6b1c3b7c419ea92d16a6b7416db8f258377cb1dba491cbef9e0e2878bf128":
        "CDW dedicated server (CDW.exe)",
}

INI_FOR_MODE = {
    "smoothed": ["bSmoothFrameRate=TRUE",
                 "MaxSmoothedFrameRate=<your number, e.g. 165>",
                 "MinSmoothedFrameRate=22"],
    "netspeed": ["bSmoothFrameRate=FALSE"],
    "uncapped": ["bSmoothFrameRate=FALSE"],
}


# ---------------------------------------------------------------------------
# Minimal PE32+ reader
#
# The old "file_offset = VA - image_base - 0xC00" shortcut only holds inside
# .text. Ceiling B's operand is a float in .rdata, so following it needs the
# real section table.
# ---------------------------------------------------------------------------

class PEError(Exception):
    pass


class PE:
    def __init__(self, data):
        if data[:2] != b"MZ":
            raise PEError("not an MZ image")
        e_lfanew = int.from_bytes(data[0x3C:0x40], "little")
        if data[e_lfanew:e_lfanew + 4] != b"PE\0\0":
            raise PEError("bad PE signature")
        coff = e_lfanew + 4
        n_sections = int.from_bytes(data[coff + 2:coff + 4], "little")
        size_opt = int.from_bytes(data[coff + 16:coff + 18], "little")
        opt = coff + 20
        if int.from_bytes(data[opt:opt + 2], "little") != 0x20B:
            raise PEError("not PE32+ (x64)")
        self.image_base = int.from_bytes(data[opt + 24:opt + 32], "little")
        tbl = opt + size_opt
        self.sections = []
        for i in range(n_sections):
            s = tbl + i * 40
            self.sections.append((
                data[s:s + 8].rstrip(b"\0").decode("latin-1"),
                int.from_bytes(data[s + 12:s + 16], "little"),   # VirtualAddress
                int.from_bytes(data[s + 8:s + 12], "little"),    # VirtualSize
                int.from_bytes(data[s + 20:s + 24], "little"),   # PointerToRawData
                int.from_bytes(data[s + 16:s + 20], "little"),   # SizeOfRawData
            ))
        if not self.sections:
            raise PEError("no sections")

    def section_bounds(self, name):
        """(file_start, file_end) of a named section's raw data."""
        for nm, _va, _vs, raw, rs in self.sections:
            if nm == name:
                return raw, raw + rs
        raise PEError("no %s section" % name)

    def va_to_off(self, va):
        rva = va - self.image_base
        for _nm, vaddr, vsize, raw, rs in self.sections:
            span = max(vsize, rs)
            if vaddr <= rva < vaddr + span:
                off = raw + (rva - vaddr)
                return off if off < raw + rs else None
        return None

    def off_to_va(self, off):
        for _nm, vaddr, _vs, raw, rs in self.sections:
            if raw <= off < raw + rs:
                return self.image_base + vaddr + (off - raw)
        return None


# ---------------------------------------------------------------------------
# Sites
# ---------------------------------------------------------------------------

class ResolveError(Exception):
    pass


class Site:
    """A patch bound to a concrete file: a window, an index into it, new bytes."""

    def __init__(self, name, note, modes, window_off, va, window, index, new, how):
        self.name = name
        self.note = note
        self.modes = set(modes)
        self.window_off = window_off
        self.va = va
        self.window = bytes(window)
        self.index = index
        self.new = bytes(new)
        self.how = how

    @property
    def offset(self):
        return self.window_off + self.index

    @property
    def old(self):
        return self.window[self.index:self.index + len(self.new)]

    def patched_window(self):
        w = bytearray(self.window)
        w[self.index:self.index + len(self.new)] = self.new
        return bytes(w)


class FixedPatch:
    def __init__(self, name, va, window_off, window, index, new, note, modes):
        self.name = name
        self.va = va
        self.window_off = window_off
        self.window = bytes(window)
        self.index = index
        self.new = bytes(new)
        self.note = note
        self.modes = set(modes)

    @property
    def old(self):
        return self.window[self.index:self.index + len(self.new)]

    def describe(self):
        return "file 0x%06X (fixed)" % (self.window_off + self.index)

    def bind(self, data, pe):
        end = self.window_off + len(self.window)
        if end > len(data):
            raise ResolveError("window runs past end of file")
        return Site(self.name, self.note, self.modes, self.window_off, self.va,
                    self.window, self.index, self.new, "fixed offset")


def sig_regex(sig):
    return re.compile(b"".join(b"." if b is None else re.escape(bytes([b]))
                               for b in sig), re.DOTALL)


class SigPatch:
    """
    A site located by wildcarded byte pattern instead of a hardcoded offset.

    The byte being edited is a wildcard in the pattern, so an already-patched
    file still matches and is reported as 'patched' rather than 'mismatch'.

    rip_operand_at, when set, is the offset within the match of a RIP-relative
    disp32 whose instruction ends at rip_end_at. The target is followed through
    the section table and required to equal const_bytes. This is what makes the
    match a *semantic* one - it is not merely instruction-shaped, it is
    demonstrably comparing against 120.0f.
    """

    def __init__(self, name, sig, index, old, new, note, modes,
                 rip_operand_at=None, rip_end_at=None, const_bytes=None,
                 prefer_prefix=None, section=".text"):
        self.name = name
        self.sig = list(sig)
        self.index = index
        self.old = bytes(old)
        self.new = bytes(new)
        self.note = note
        self.modes = set(modes)
        self.rip_operand_at = rip_operand_at
        self.rip_end_at = rip_end_at
        self.const_bytes = const_bytes
        self.prefer_prefix = list(prefer_prefix) if prefer_prefix else None
        self.section = section
        self._rx = sig_regex(self.sig)
        if self.sig[index] is not None:
            raise ValueError("patch index must be a wildcard in the signature")

    def describe(self):
        return "resolved by signature at patch time"

    # -- resolution ---------------------------------------------------------

    def _const_ok(self, data, pe, off):
        if self.rip_operand_at is None:
            return True, None
        d = data[off + self.rip_operand_at:off + self.rip_operand_at + 4]
        disp = int.from_bytes(d, "little", signed=True)
        va = pe.off_to_va(off)
        if va is None:
            return False, None
        target = va + self.rip_end_at + disp
        toff = pe.va_to_off(target)
        if toff is None:
            return False, target
        return data[toff:toff + 4] == self.const_bytes, target

    def _prefix_ok(self, data, off):
        if not self.prefer_prefix:
            return True
        n = len(self.prefer_prefix)
        if off < n:
            return False
        got = data[off - n:off]
        return all(p is None or p == g for p, g in zip(self.prefer_prefix, got))

    def candidates(self, data, pe):
        lo, hi = pe.section_bounds(self.section)
        out = []
        for m in self._rx.finditer(data, lo, hi):
            off = m.start()
            edit = data[off + self.index:off + self.index + len(self.old)]
            if edit != self.old and edit != self.new:
                continue          # neither pre- nor post-patch form
            ok, target = self._const_ok(data, pe, off)
            out.append((off, ok, target, self._prefix_ok(data, off)))
        return out

    def bind(self, data, pe):
        cands = self.candidates(data, pe)
        good = [c for c in cands if c[1]]

        if not good:
            raise ResolveError(
                "no site matched (%d shape-only candidate(s), none comparing "
                "against the expected constant)" % len(cands))

        if len(good) > 1:
            pref = [c for c in good if c[3]]
            if len(pref) != 1:
                raise ResolveError(
                    "ambiguous - %d sites matched at %s; refusing to guess"
                    % (len(good),
                       ", ".join("0x%X" % pe.off_to_va(c[0]) for c in good)))
            good = pref

        off, _ok, _target, prefixed = good[0]
        window = data[off:off + len(self.sig)]
        # Normalise to the pre-patch form so Site.old/patched_window() are the
        # canonical pair regardless of the file's current state.
        w = bytearray(window)
        w[self.index:self.index + len(self.old)] = self.old
        how = "signature" if prefixed else "signature (vtable-call prefix absent)"
        # Site.va is the VA of the byte being EDITED, not of the window start,
        # so the VA and the file offset in the report name the same byte.
        return Site(self.name, self.note, self.modes, off,
                    pe.off_to_va(off + self.index),
                    bytes(w), self.index, self.new, how)


# ---------------------------------------------------------------------------
# Ceiling B - the frame pacer's Min(rate, 120.0f)
#
# appUpdateTimeAndHandleMaxTickRate, immediately after the GetMaxTickRate
# vtable call:
#
#     FF 90 80 02 00 00        CALL  [RAX+0x280]      ; GetMaxTickRate
#     F3 0F 10 0D xx xx xx xx  MOVSS XMM1,[rip+d32]   ; -> 120.0f
#     0F 2F C1                 COMISS XMM0,XMM1
#     76 03                    JBE   +3               ; <-- 76 -> EB
#     0F 28 C1                 MOVAPS XMM0,XMM1       ; rate = 120.0f
#     0F 2F C7                 COMISS XMM0,XMM7       ; rate > 0 ?
#
# Verified directly in both clients:
#
#   CMW.exe   JBE at 0x140C25BB6 (file 0xC24FB6), constant at 0x14118BE10
#   CDW.exe   JBE at 0x140C13A56 (file 0xC12E56), constant at 0x1411AEE00
#
# both reading 00 00 F0 42. The vtable displacement is 0x280 in the clients and
# 0x278 in the dedicated-server builds, so the CALL is treated as an optional
# preferring prefix rather than part of the required pattern - the clamp is
# identified by what it compares against, not by how the value was obtained.
#
# Uniqueness, measured in CMW.exe: the 16-byte pattern alone matches 15 sites;
# adding the constant check and, if still ambiguous, the vtable-call prefix
# (unique program-wide) resolves it to one. The constant check is not decoration.
# ---------------------------------------------------------------------------

PACER_SIG = [0xF3, 0x0F, 0x10, 0x0D, None, None, None, None,   # MOVSS XMM1,[rip]
             0x0F, 0x2F, 0xC1,                                  # COMISS XMM0,XMM1
             None, 0x03,                                        # JBE +3   <-- edit
             0x0F, 0x28, 0xC1]                                  # MOVAPS XMM0,XMM1

PACER_PREFIX = [0xFF, 0x90, None, 0x02, 0x00, 0x00]             # CALL [RAX+0x2??]


def pacer_ceiling(modes):
    return SigPatch(
        name="pacer-120-ceiling",
        sig=PACER_SIG,
        index=11,
        old=[0x76],            # JBE
        new=[0xEB],            # JMP - always take the skip, never load 120.0f
        note="stop the frame pacer truncating the tick rate to 120.0f",
        modes=modes,
        rip_operand_at=4,
        rip_end_at=8,          # MOVSS is 8 bytes and starts the signature
        const_bytes=F120,
        prefer_prefix=PACER_PREFIX,
    )


# --- Chivalry: Medieval Warfare client ---------------------------------------

CMW_CLIENT = [
    FixedPatch(
        name="smoothing-120-ceiling",
        va=0x1404438D8,
        window_off=0x442CD1,
        window=[0x0F, 0x2F, 0x83, 0x00, 0x07, 0x00, 0x00,   # COMISS XMM0,[RBX+0x700]
                0x73, 0x0A,                                  # JNC   skip
                0xC7, 0x83, 0x00, 0x07, 0x00, 0x00,          # MOV   [RBX+0x700],
                0x00, 0x00, 0xF0, 0x42],                     #       120.0f
        index=7,
        new=[0xEB],                                          # JNC -> JMP
        note="stop MaxSmoothedFrameRate being forced to 120.0f at config load",
        modes={"smoothed"},
    ),
    # Ceiling A is inert in 'netspeed' (that mode turns smoothing off, so
    # MaxSmoothedFrameRate is never read) but Ceiling B is not - the raw
    # netspeed value is 30000/42 = 714, which the pacer would truncate to 120.
    pacer_ceiling({"smoothed", "netspeed"}),
    FixedPatch(
        name="netdriver-90-clamp",
        va=0x140464045,
        window_off=0x46343E,
        window=[0x81, 0x78, 0x70, 0x10, 0x27, 0x00, 0x00,   # CMP [RAX+0x70],10000
                0x7F, 0x47],                                 # JG  skip_clamp
        index=7,
        new=[0xEB],                                          # JG -> JMP
        note="skip Clamp(netspeed/MoveRepSize, 10.0f, 90.0f); cap becomes the raw value",
        modes={"netspeed", "uncapped"},
    ),
    FixedPatch(
        name="netdriver-bypass",
        va=0x140463F4F,
        window_off=0x46334C,
        window=[0x48, 0x85, 0xC9,                            # TEST RCX,RCX
                0x0F, 0x84, 0x43, 0x01, 0x00, 0x00],         # JZ  0x140464098
        index=3,
        new=[0x90, 0xE9],                                    # NOP + JMP rel32 (same rel32)
        note="skip the whole netdriver branch; its contribution stays 0.0f",
        modes={"uncapped"},
    ),
]

# --- Chivalry: Deadliest Warrior client --------------------------------------
#
# No Ceiling A. EngineConfigValidate_ClampRates (0x1404417F0) ends right after
# its four memsets and the "UEngine initialized" log; the whole tail block CMW
# has - the +0x7B4 minimum, the negative-zeroing of +0x704/+0x700, and the
# 120.0f clamp on MaxSmoothedFrameRate - is absent, and there is no store to
# UEngine+0x700 anywhere in the binary in either MOV-imm32 or MOVSS form.
#
# Ceiling B IS present, at 0x140C13A56. The earlier "CDW needs no patch"
# conclusion in this file was wrong: it was drawn from Ceiling A alone.
#
# The netdriver sites have not been mapped in this build, so 'netspeed' and
# 'uncapped' are refused here rather than approximated.

CDW_CLIENT = [
    pacer_ceiling({"smoothed"}),
]

TARGETS = {
    "bb7b1f52e49bf647e9ec24c5745d36427f725a18442355cd77335c7481facdaa": {
        "label": "Chivalry: Medieval Warfare client (CMW.exe)",
        "patches": CMW_CLIENT,
        "modes": set(MODES),
    },
    "d27933af73d3d3d3af50ea527eee546cf833a7e7e2b3ec7f7541bc2e4e6a9f5c": {
        "label": "Chivalry: Deadliest Warrior client (CDW.exe)",
        "patches": CDW_CLIENT,
        "modes": {"smoothed"},
        "modes_note": (
            "This build has no Ceiling A - its config validator never clamps\n"
            "  MaxSmoothedFrameRate - so 'smoothed' only needs the pacer site.\n"
            "  The netdriver sites have not been mapped here, so 'netspeed' and\n"
            "  'uncapped' are refused rather than guessed at."
        ),
    },
}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def hexs(b):
    return " ".join("%02X" % x for x in b) if b else "<none>"


def is_readonly(path):
    """
    True if the file is marked read-only.

    The owner write bit, not os.access(). On Windows os.stat reflects the
    FILE_ATTRIBUTE_READONLY flag in S_IWRITE, so one test covers both platforms
    - and unlike os.access it reports the file's actual state rather than
    whether this particular process could bypass it, which root can.
    """
    import stat as _s
    return not (path.stat().st_mode & _s.S_IWRITE)


def set_readonly(path, on):
    import stat as _s
    mode = path.stat().st_mode
    if on:
        path.chmod(mode & ~(_s.S_IWRITE | _s.S_IWGRP | _s.S_IWOTH))
    else:
        path.chmod(mode | _s.S_IWRITE)


def classify(data, site):
    end = site.window_off + len(site.window)
    if end > len(data):
        return "mismatch", None
    got = bytes(data[site.window_off:end])
    if got == site.window:
        return "unpatched", got
    if got == site.patched_window():
        return "patched", got
    return "mismatch", got


def cmd_targets():
    print("Client binaries this script knows:\n")
    for digest, prof in TARGETS.items():
        print("  %s" % prof["label"])
        print("    sha256 %s" % digest)
        print("    modes  %s" % ", ".join(sorted(prof["modes"])))
        for p in prof["patches"]:
            print("    %-22s %-34s %s -> %s   modes: %s"
                  % (p.name, p.describe(), hexs(p.old), hexs(p.new),
                     ",".join(sorted(p.modes))))
        print()
    print("Server binaries are handled by tickmod_patch.py, not this script.")


def main():
    ap = argparse.ArgumentParser(
        description="Remove the frame-rate ceilings from a Chivalry CLIENT binary.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="modes: " + ", ".join(MODES) + "   (default: %s)" % DEFAULT_MODE)
    ap.add_argument("binary", type=Path, nargs="?",
                    help="CMW.exe or CDW.exe (the game, not the server)")
    ap.add_argument("--mode", choices=MODES, default=DEFAULT_MODE)
    ap.add_argument("--check", action="store_true", help="report only, write nothing")
    ap.add_argument("--revert", action="store_true", help="restore from the .bak")
    ap.add_argument("--targets", action="store_true", help="list known clients and sites")
    ap.add_argument("--force", action="store_true",
                    help="accept an unrecognised SHA-256")
    ap.add_argument("--overwrite-backup", action="store_true",
                    help="replace an existing .bak (default is to keep it, since "
                         "the existing one is the pristine copy)")
    args = ap.parse_args()

    if args.targets:
        cmd_targets()
        return 0

    if args.binary is None:
        ap.error("a binary is required (or use --targets)")

    path = args.binary
    if not path.is_file():
        sys.exit("error: no such file: %s" % path)

    backup = path.with_suffix(path.suffix + ".bak")

    if args.revert:
        if not backup.is_file():
            sys.exit("error: no backup at %s" % backup)
        shutil.copy2(backup, path)
        print("reverted %s from %s" % (path.name, backup.name))
        return 0

    digest = sha256(path)

    if digest in SERVER_HASHES:
        sys.exit(
            "error: that is a SERVER binary - %s\n"
            "       This script is client-only. Use tickmod_patch.py for server\n"
            "       tick-rate work; it carries both 120Hz ceilings, and patching only\n"
            "       one of them leaves the server silently capped at 120."
            % SERVER_HASHES[digest])

    profile = TARGETS.get(digest)
    if profile is None and not args.force:
        sys.exit(
            "error: unrecognised build\n"
            "       sha256 %s\n"
            "       known clients:\n" % digest
            + "".join("         %s  (%s)\n" % (h, p["label"]) for h, p in TARGETS.items())
            + "       If you have already patched this file, --revert first.\n"
              "       Otherwise re-run with --force; every site is still resolved and\n"
              "       byte-checked, so a genuinely different build will still fail."
        )
    if profile is None:
        print("WARNING: unrecognised build, proceeding on --force with CMW sites.")
        print("         Fixed-offset sites are very likely wrong on a different build;")
        print("         they will fail their window check rather than misapply.")
        profile = TARGETS["bb7b1f52e49bf647e9ec24c5745d36427f725a18442355cd77335c7481facdaa"]

    if args.mode not in profile["modes"]:
        msg = ("error: mode '%s' is not mapped for %s\n       available: %s"
               % (args.mode, profile["label"], ", ".join(sorted(profile["modes"]))))
        if profile.get("modes_note"):
            msg += "\n\n  " + profile["modes_note"]
        sys.exit(msg)

    raw = path.read_bytes()
    try:
        pe = PE(raw)
    except PEError as e:
        sys.exit("error: cannot parse PE headers (%s)" % e)

    print("file    %s" % path)
    print("sha256  %s" % digest)
    print("build   %s" % profile["label"])
    print("mode    %s" % args.mode)
    print("base    0x%X   sections: %s"
          % (pe.image_base, ", ".join(s[0] for s in pe.sections)))
    print()

    # Every site has a TARGET state for the chosen mode: patched if the mode
    # claims it, original otherwise. Sites belonging to another mode are not a
    # reason to refuse - they are simply reverted. This mirrors ChivUnlock.exe,
    # and it is what makes switching modes a single command instead of
    # --revert-then-apply.
    sites, blocking = [], False
    for p in profile["patches"]:
        want = "patched" if args.mode in p.modes else "unpatched"
        try:
            site = p.bind(raw, pe)
        except ResolveError as e:
            print("! %s" % p.name)
            print("    could not locate: %s" % e)
            print()
            if want == "patched":
                blocking = True     # a site we must apply is missing
            continue

        state, got = classify(raw, site)
        action = "none" if state == want else (
                 "apply" if want == "patched" else "revert")
        mark = {"none": "  ", "apply": "+ ", "revert": "- "}[action]
        if state == "mismatch":
            mark, action = "! ", "none"
        print("%s%s%s" % (mark, site.name,
                          {"none": "", "apply": "   [will apply]",
                           "revert": "   [will REVERT - belongs to another mode]"}[action]))
        print("    VA 0x%X  file 0x%X   [%s]" % (site.va, site.offset, site.how))
        print("    %s" % site.note)
        if state == "mismatch":
            print("    expected %s" % hexs(site.window))
            print("    found    %s" % hexs(got))
            blocking = True         # unknown bytes anywhere: refuse outright
        else:
            print("    %s -> %s   (currently %s)"
                  % (hexs(site.old), hexs(site.new), state))
        print()
        sites.append((site, state, want, action))

    todo = [(s, w) for s, _st, w, a in sites if a != "none"]

    if blocking:
        sys.exit("error: a site failed to resolve or is in an unrecognised state "
                 "- nothing was changed.")

    if not todo:
        print("nothing to do: the file is already exactly what mode '%s' wants" % args.mode)
    else:
        applying = sum(1 for _s, w in todo if w == "patched")
        reverting = len(todo) - applying
        if args.check:
            print("--check: would apply %d and revert %d site(s), nothing written"
                  % (applying, reverting))
            return 0

        if backup.exists() and not args.overwrite_backup:
            print("backup  %s already exists, keeping it (it is the pristine copy;"
                  " --overwrite-backup to replace)" % backup.name)
        else:
            shutil.copy2(path, backup)
            print("backup  %s" % backup.name)

        # Read-only is a deliberate choice for plenty of people, so it is
        # cleared for the write and put back afterwards - never just stripped.
        was_ro = is_readonly(path)
        if was_ro:
            print("readonly %s is read-only; clearing for the write, will restore"
                  % path.name)
            set_readonly(path, False)
        try:
            data = bytearray(raw)
            for s, w in todo:
                data[s.offset:s.offset + len(s.new)] = (
                    s.new if w == "patched" else s.old)
            path.write_bytes(bytes(data))

            fresh = path.read_bytes()
            bad = [s.name for s, _st, w, a in sites
                   if a != "none" and classify(fresh, s)[0] != w]
            if bad:
                shutil.copy2(backup, path)
                sys.exit("error: post-write verification failed for %s"
                         " - reverted from backup" % bad)
        finally:
            if was_ro:
                set_readonly(path, True)

        print("applied %d, reverted %d, verified on disk" % (applying, reverting))
        print("new sha256 %s" % sha256(path))

    print()
    print("Now set these in the CLIENT's UDKEngine.ini, which lives under")
    print("Documents\\My Games\\Chivalry Medieval Warfare\\UDKGame\\Config\\ -")
    print("NOT the copy in the install directory:")
    print()
    print("  [Engine.Engine]")
    for line in INI_FOR_MODE[args.mode]:
        print("      %s" % line)
    print()
    print("  The same three keys also appear ~350 lines further down under")
    print("  [UnrealEd.EditorEngine], which only the editor reads and which ships")
    print("  with bSmoothFrameRate=FALSE. Editing that one changes nothing and")
    print("  looks exactly like this patch failed.")
    if args.mode == "smoothed":
        print()
        print("Do NOT run the UNCAPFPS console command. It clears bSmoothFrameRate,")
        print("which is the flag this mode depends on. Remove it from any autoexec")
        print("or keybind. You should not need RivaTuner or a driver-level limiter")
        print("either - the engine is doing the limiting now, and it paces the game")
        print("thread, which is what ReplicateMove runs on.")
    else:
        print()
        print("Reminder: this mode leaves the game loop unpaced or netspeed-paced.")
        print("See the teleporting/packet-loss note at the top of this file.")
    print()
    print("Steam's 'Verify integrity of game files' will undo this, as will --revert.")
    print("After any game update the script will refuse on the new build - intended.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
