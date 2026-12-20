#!/usr/bin/env python3
# Read-only: print everything on a GallaOS card that U-Boot/the SPL/the kernel depend on and a PC could change.
# Run it on the card while it still boots, run it again after the card has been in the PC, and compare the two outputs
# (save them with  > before.txt  and  > after.txt, then send both).
#   Windows (as Administrator):  py dump-gpt.py \\.\PhysicalDriveN > before.txt      (N = Disk number in Disk Management)
#   Linux:                       sudo python3 dump-gpt.py /dev/sdX > before.txt      (also works on a .img)
import hashlib, os, struct, sys, uuid, zlib
SECT = 512
if len(sys.argv) != 2: sys.exit("usage: dump-gpt.py <device-or-image>")
f = open(sys.argv[1], "rb", buffering=0)
def rd(lba, n=1):
    f.seek(lba * SECT); return f.read(n * SECT)
def sha(lba, n):
    h = hashlib.sha256()
    for i in range(0, n, 2048): h.update(rd(lba + i, min(2048, n - i)))
    return h.hexdigest()[:16]
try: size = f.seek(0, os.SEEK_END) // SECT
except OSError: size = 0
print("source:", sys.argv[1], "| sectors:", size or "unknown")

m = rd(0)
print("\n[protective MBR] signature", m[510:512].hex(), "| disk signature", m[440:444].hex(), "| boot code non-zero:", any(m[:440]))
for i in range(4):
    e = m[446 + 16 * i:462 + 16 * i]
    if any(e): print("  entry %d: %s" % (i + 1, e.hex()))

def hdr(lba, label):
    h = rd(lba)
    print("\n[%s @ LBA %d]" % (label, lba))
    if h[:8] != b"EFI PART": print("  NO GPT HEADER (first bytes %s)" % h[:8].hex()); return None
    hsz, crc = struct.unpack_from("<II", h, 12)
    cur, bak, first, last = struct.unpack_from("<QQQQ", h, 24)
    guid = uuid.UUID(bytes_le=h[56:72]); el, n, es, ecrc = struct.unpack_from("<QIII", h, 72)
    z = bytearray(h[:hsz]); struct.pack_into("<I", z, 16, 0)
    tbl = rd(el, (n * es + SECT - 1) // SECT)[:n * es]
    print("  header CRC %s | entries CRC %s | disk GUID %s" % (
        "ok" if zlib.crc32(bytes(z)) & 0xFFFFFFFF == crc else "BAD",
        "ok" if zlib.crc32(tbl) & 0xFFFFFFFF == ecrc else "BAD", guid))
    print("  this=%d backup=%d usable=%d..%d entries@%d x%d (size %d)" % (cur, bak, first, last, el, n, es))
    if size: print("  last disk LBA = %d  (%s)" % (size - 1, "backup header is at the end of the disk" if label == "primary GPT" and bak == size - 1 else "backup NOT at end of disk" if label == "primary GPT" else ""))
    return tbl, n, es, bak

g = hdr(1, "primary GPT")
parts = {}
if g:
    tbl, n, es, bak = g
    print("\n[partitions]")
    for i in range(n):
        e = tbl[i * es:(i + 1) * es]
        if not any(e[:16]): continue
        a, b, at = struct.unpack_from("<QQQ", e, 32)
        nm = e[56:128].decode("utf-16le", "replace").split("\0")[0]
        parts[nm] = (a, b)
        print("  %d  %-9s %d..%d (%d MiB)  type %s  attrs 0x%016x  part GUID %s" % (i + 1, nm, a, b, (b - a + 1) // 2048, uuid.UUID(bytes_le=e[:16]), at, uuid.UUID(bytes_le=e[16:32])))
    b = hdr(bak, "backup GPT") if bak and (not size or bak < size) else None
    if b and b[0] != tbl: print("  !! backup entry table differs from the primary")
    print("\n[contents]")
    if "uboot" in parts:
        a, e = parts["uboot"]; print("  uboot: magic %s, sha256(first 1 MiB) %s" % (rd(a)[:4], sha(a, 2048)))
    if "GALLA" in parts:
        a, e = parts["GALLA"]; bs = rd(a)
        print("  GALLA boot sector: OEM %r, label %r, FAT32 sig %r, 55AA %s, dirty-flag byte 0x%02x" % (bs[3:11], bs[71:82], bs[82:90], bs[510:512] == b"\x55\xaa", bs[65]))
        print("  GALLA first 4 MiB sha256 %s (Image/dtb live here)" % sha(a, 8192))
    if "GALLASYS" in parts:
        a, e = parts["GALLASYS"]; print("  GALLASYS: magic %s (squashfs = 68737173), sha256(first 4 MiB) %s" % (rd(a)[:4].hex(), sha(a, 8192)))
    if "ROMS" in parts:
        a, e = parts["ROMS"]; bs = rd(a); print("  ROMS: OEM %r, FAT32 sig %r, label %r" % (bs[3:11], bs[82:90], bs[71:82]))
