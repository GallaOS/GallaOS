#!/usr/bin/env python3
# Check a GallaOS SD card (block device) or card image (.img) for everything the RG Rotate's boot chain needs, in the
# order the device looks at it. Run it on a PC with the card in a reader (read-only, nothing is written):
#   check-sdcard.py /dev/sdX            (Linux; use sudo if needed)
#   check-sdcard.py galla-sdcard.img    (an unpacked release image)
# Exit 0 only if every hard check passes.
#
# What the custom SPL does (thwonp/ums512_spl, chipram/nand_spl/emmc_boot.c + part_efi.c): it initialises the SD card, reads the
# primary GPT (or the backup one at the last LBA) and looks for a partition NAMED "uboot" (it checks the GPT signature and that
# the header's own LBA is right, no CRC). Only then does it load U-Boot from that partition; in every other case it silently
# boots the eMMC, i.e. stock Android. The DHTB header of that U-Boot (SHA-256 of the payload) is verified by the BootROM/SPL.
import hashlib, struct, subprocess, shutil, sys, uuid
ESP = uuid.UUID("C12A7328-F81F-11D2-BA4B-00A0C93EC93B")

SECT = 512
bad = 0
def ok(m):   print(f"  ok    {m}")
def warn(m): print(f"  WARN  {m}")
def fail(m):
    global bad; bad = 1; print(f"  FAIL  {m}")

if len(sys.argv) != 2:
    sys.exit("usage: check-sdcard.py <device-or-image>")
path = sys.argv[1]
try:
    f = open(path, "rb")
except OSError as e:
    sys.exit(f"cannot open {path}: {e}")

def read(lba, n=1):
    f.seek(lba * SECT); return f.read(n * SECT)

print(f"Checking {path}")
hdr = read(1)
if hdr[0:8] != b"EFI PART":
    # the SPL then tries the backup header at the last LBA
    f.seek(0, 2); last = f.tell() // SECT - 1
    hdr2 = read(last) if last > 1 else b""
    if hdr2[0:8] == b"EFI PART":
        warn("primary GPT header is missing but the backup one is valid (the SPL accepts that)")
        hdr, hdr_lba = hdr2, last
    else:
        fail("no GPT on this card (no \"EFI PART\" header at LBA 1 or at the last LBA). The SPL cannot find \"uboot\" and boots "
             "Android. The card was probably written as MBR/exFAT, or not written with the full galla-sdcard.img")
        sys.exit(1)
else:
    hdr_lba = 1
my_lba, = struct.unpack_from("<Q", hdr, 0x18)
if my_lba != hdr_lba:
    fail(f"GPT header says it lives at LBA {my_lba}, but it was found at LBA {hdr_lba}; the SPL rejects that")
else:
    ok("GPT header valid")
ent_lba, nent, esz = struct.unpack_from("<QII", hdr, 0x48)
data = read(ent_lba, max(1, (min(nent, 128) * esz + SECT - 1) // SECT))
parts = []
ptypes = {}
for i in range(min(nent, 128)):
    e = data[i * esz:(i + 1) * esz]
    if len(e) < 128 or e[:16] == b"\0" * 16: continue
    first, last_ = struct.unpack_from("<QQ", e, 32)
    name = e[56:128].decode("utf-16le", "replace").split("\0")[0]
    attrs, = struct.unpack_from("<Q", e, 48)
    parts.append((i + 1, name, first, last_))
    ptypes[i + 1] = (uuid.UUID(bytes_le=e[:16]), attrs)
for n, name, a, b in parts:
    print(f"        p{n}: {name!r:14} LBA {a}-{b}  ({(b - a + 1) * SECT // (1024 * 1024)} MiB)")

# 1) the partition the SPL looks for
ub = [p for p in parts if p[1] in ("uboot", "uboot_a", "uboot_b")]
if not ub:
    fail("no partition named exactly \"uboot\" (names are case-sensitive). The SPL falls back to the eMMC and boots Android. "
         "Rebuild/re-flash the card from galla-sdcard.img; a build made with ALLOW_NO_UBOOT=1 has no such partition")
else:
    n, name, a, b = ub[0]
    ok(f"partition \"{name}\" is p{n}")
    if n != 1: warn("uboot is not partition 1 (GallaOS images always put it first)")
    raw = read(a, 4)
    if raw[0:4] != b"DHTB":
        fail("the uboot partition does not start with a DHTB header (empty, or a plain u-boot-dtb.bin). The SPL will not run it. "
             "Write uboot_dhtb.img to it raw")
    else:
        size, = struct.unpack_from("<I", raw, 0x30)
        total = 0x200 + (size + 511) // 512 * 512
        if total > (b - a + 1) * SECT:
            fail("the U-Boot image is bigger than the uboot partition")
        else:
            payload = (read(a, total // SECT + 1))[0x200:0x200 + size]
            if hashlib.sha256(payload).digest() == raw[8:0x28]:
                ok(f"DHTB header and SHA-256 match ({size} byte payload)")
            else:
                fail("DHTB SHA-256 does not match the payload: the U-Boot was written corrupted or truncated (bad card/reader?). "
                     "Re-write it and run this check again")

# 2) the partition U-Boot's extlinux scan reads (mmc 1:2)
p2 = next((p for p in parts if p[0] == 2), None)
if not p2:
    fail("no partition 2: U-Boot scans mmc 1:2 for /extlinux/extlinux.conf")
else:
    n, name, a, b = p2
    ptype, attrs = ptypes[2]
    if ptype == ESP:
        ok("p2 is an EFI System Partition (U-Boot boots it; survives a Windows PC)")
    elif attrs & 4:
        fail("p2 is only bootable through the legacy-BIOS-bootable flag. Windows removes that flag when it mounts the card, "
             "which is why a card stops booting after it has been in a PC. Run scripts/fix-sdcard.py on it (or rebuild the image)")
    else:
        fail("p2 is neither an EFI System Partition nor flagged bootable: U-Boot will not boot from it "
             "(this is what a Windows PC does to an older card). Run scripts/fix-sdcard.py on it")
    if name != "GALLA": warn(f"p2 is named {name!r}, GallaOS names it \"GALLA\" (U-Boot only cares that it is partition 2)")
    bs = read(a)
    if bs[510:512] != b"\x55\xaa" or b"FAT" not in bs[0x52:0x5a] + bs[0x36:0x3b]:
        fail("p2 does not hold a FAT filesystem")
    else:
        ok("p2 is FAT")
        if shutil.which("mdir"):
            spec = f"{path}@@{a * SECT}"
            r = subprocess.run(["mdir", "-b", "-s", "-i", spec, "::"], capture_output=True, text=True)
            names = {l.strip().lower() for l in r.stdout.splitlines()}
            for need in ("::/image", "::/extlinux/extlinux.conf", "::/ums512-rg-rotate.dtb"):
                (ok if need in names else fail)(f"p2 has {need[2:]}" if need in names else
                    f"p2 is missing {need[2:]} (U-Boot cannot find a kernel to boot; this hangs or drops to U-Boot, it does not give Android)")
        else:
            warn("mtools not installed: skipped the file check on p2")
if not any(p[1] == "GALLASYS" for p in parts):
    fail("no GALLASYS partition: the kernel has no root filesystem to switch to")

print()
if bad:
    print("RESULT: this card will NOT boot GallaOS. Fix the FAIL lines above.")
    sys.exit(1)
print("RESULT: the card looks bootable as far as the SPL and U-Boot are concerned.\n"
      "If the device still boots Android, it is not this card's layout: see 'Boots Android instead of GallaOS' in the troubleshooting guide\n"
      "(SPL, held skip buttons, or the SD card failing to initialise).")
