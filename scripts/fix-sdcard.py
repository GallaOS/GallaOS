#!/usr/bin/env python3
# Repair a GallaOS SD card (or .img) that stopped booting after it was in a Windows PC.
# Windows drops the GPT "legacy BIOS bootable" flag from the GALLA partition; U-Boot then refuses to boot it.
# This sets GALLA (partition 2) to the EFI System Partition type, which Windows leaves alone, and sets the flag again.
# Only the GPT entry of partition 2 changes (in the primary AND the backup table, CRCs recomputed). No file is touched.
#
#   Windows (PowerShell/cmd as Administrator, card is "Disk N" in Disk Management):  py fix-sdcard.py \\.\PhysicalDriveN
#   Linux  (sudo):                                                                    python3 fix-sdcard.py /dev/sdX
#   an image:                                                                         python3 fix-sdcard.py galla-sdcard.img
import struct, sys, uuid, zlib

SECT = 512
ESP = uuid.UUID("C12A7328-F81F-11D2-BA4B-00A0C93EC93B")

if len(sys.argv) != 2:
    sys.exit("usage: fix-sdcard.py <device-or-image>")
try:
    f = open(sys.argv[1], "r+b", buffering=0)
except OSError as e:
    sys.exit(f"cannot open {sys.argv[1]} for writing: {e} (on Windows run as Administrator)")

def rd(lba, n=1):
    f.seek(lba * SECT); return f.read(n * SECT)
def wr(lba, data):
    f.seek(lba * SECT); f.write(data)

def load(lba):
    h = bytearray(rd(lba))
    if h[:8] != b"EFI PART": return None
    hsz, = struct.unpack_from("<I", h, 12)
    ent_lba, nent, esz = struct.unpack_from("<QII", h, 0x48)
    tbl = bytearray(rd(ent_lba, (nent * esz + SECT - 1) // SECT))
    return h, hsz, ent_lba, nent, esz, tbl

def patch(lba):
    g = load(lba)
    if not g: return False
    h, hsz, ent_lba, nent, esz, tbl = g
    e = bytearray(tbl[esz:2 * esz])               # partition 2
    name = e[56:128].decode("utf-16le", "replace").split("\0")[0]
    if name != "GALLA":
        sys.exit(f"partition 2 is named {name!r}, not GALLA: this does not look like a GallaOS card, nothing changed")
    e[0:16] = ESP.bytes_le
    struct.pack_into("<Q", e, 48, struct.unpack_from("<Q", e, 48)[0] | 4)
    tbl[esz:2 * esz] = e
    struct.pack_into("<I", h, 0x58, zlib.crc32(bytes(tbl[:nent * esz])) & 0xFFFFFFFF)
    struct.pack_into("<I", h, 16, 0)
    struct.pack_into("<I", h, 16, zlib.crc32(bytes(h[:hsz])) & 0xFFFFFFFF)
    wr(ent_lba, bytes(tbl))
    wr(lba, bytes(h))
    return True

hdr = load(1)
if not hdr:
    sys.exit("no GPT header at LBA 1: not a GallaOS card, nothing changed")
backup, = struct.unpack_from("<Q", hdr[0], 0x20)
patch(1)
if backup > 1 and patch(backup):
    print("fixed primary and backup GPT")
else:
    print("fixed primary GPT (no backup header found)")
f.flush()
print("Done: GALLA is now an EFI System Partition. Run scripts/check-sdcard.py on the card to confirm, then put it back in the device.")
