#!/bin/sh
# Off-device test of galla-coreinst.  usage: tests/coreinst-test.sh
here="$(cd "$(dirname "$0")" && pwd)"
t="$(mktemp -d)"; trap 'rm -rf "$t"' EXIT
mkdir -p "$t/lib" "$t/roms/cores"
touch "$t/lib/snes9x_libretro.so" "$t/lib/fceumm_libretro.so" "$t/roms/cores/snes9x2010_libretro.so"
printf 'snes|Super Nintendo|SNES|snes9x_libretro.so|.sfc\nnes|NES|NES|fceumm_libretro.so|.nes\n' >"$t/cores.conf"
mkdir -p "$t/pack"
export PACK_DIR="$t/pack"   # stands in for ROMS:/galla/cores (built-in cores moved out of the initramfs)
export CORE_DIR="$t/lib" ROMS="$t/roms" CORES_CONF="$t/cores.conf" CORELIST_CONF="$here/../src/corelist.conf"
c="sh $here/../src/galla-coreinst"
fail=0
check() { if [ "$2" != "$3" ]; then echo "FAIL $1: got [$2] want [$3]"; fail=1; fi; }
row() { $c list | grep "^$1|$2|" | cut -d'|' -f4,5; }

check "builtin default" "$(row snes snes9x_libretro.so)" "1|default"
check "alt ready" "$(row snes snes9x2010_libretro.so)" "0|ready"
check "alt missing" "$(row nes nestopia_libretro.so)" "0|missing"
check "no duplicate rows" "$($c list | grep -c '^snes|snes9x_libretro.so|')" "1"
$c install snes9x2010_libretro.so; check "install" "$(row snes snes9x2010_libretro.so)" "0|installed"
$c use snes snes9x2010_libretro.so
check "use" "$(row snes snes9x2010_libretro.so)" "0|default"
check "builtin no longer default" "$(row snes snes9x_libretro.so)" "1|installed"
check "default path" "$($c default snes)" "$t/roms/galla/cores/snes9x2010_libretro.so"
$c use nes snes9x2010_libretro.so; $c use snes builtin
check "use builtin" "$($c default snes)" "$t/lib/snes9x_libretro.so"
check "other system untouched" "$(cat "$t/roms/galla/core-defaults")" "nes|snes9x2010_libretro.so"
$c use snes snes9x2010_libretro.so; $c remove snes9x2010_libretro.so
check "remove deletes" "$(row snes snes9x2010_libretro.so)" "0|ready"
check "remove clears defaults" "$(cat "$t/roms/galla/core-defaults")" ""
check "falls back to builtin" "$($c default snes)" "$t/lib/snes9x_libretro.so"
$c install nestopia_libretro.so 2>/dev/null; check "install missing fails" "$?" "2"
$c install '../evil' 2>/dev/null; check "bad name rejected" "$?" "1"
$c use snes nothere_libretro.so 2>/dev/null; check "use uninstalled fails" "$?" "1"
check "find builtin" "$($c find fceumm_libretro.so)" "$t/lib/fceumm_libretro.so"

# a built-in core that was moved to the boot partition (pack dir) still counts as built in and installed
printf 'n64|Nintendo 64|N64|mupen64plus_next_libretro.so|.z64\n' >>"$t/cores.conf"
check "packed builtin missing" "$(row n64 mupen64plus_next_libretro.so)" "1|missing"
touch "$t/pack/mupen64plus_next_libretro.so"
check "packed builtin default" "$(row n64 mupen64plus_next_libretro.so)" "1|default"
check "find packed" "$($c find mupen64plus_next_libretro.so)" "$t/pack/mupen64plus_next_libretro.so"
check "default packed" "$($c default n64)" "$t/pack/mupen64plus_next_libretro.so"
touch "$t/lib/mupen64plus_next_libretro.so"
check "initramfs wins over pack" "$($c find mupen64plus_next_libretro.so)" "$t/lib/mupen64plus_next_libretro.so"
rm -f "$t/lib/mupen64plus_next_libretro.so" "$t/pack/mupen64plus_next_libretro.so"
check "default names initramfs path when absent" "$($c default n64)" "$t/lib/mupen64plus_next_libretro.so"

# Every configured system must appear in the installer (its built-in core is
# always listed); every optional catalog entry must refer to a configured system.
repo_cores="$here/../../../../board/rg-rotate/overlay/etc/galla/cores.conf"
if [ -f "$repo_cores" ]; then
	CORES_CONF="$repo_cores" $c list >"$t/all-systems.list"
	while IFS='|' read -r dir _ _ core _; do
		case "$dir" in ''|'#'*) continue ;; esac
		case "$core" in @*) continue ;; esac   # standalone emulator (e.g. @galla-triforce), not a libretro core: nothing to install
		if ! grep -q "^$dir|" "$t/all-systems.list"; then echo "FAIL installer missing system: $dir"; fail=1; fi
	done < "$repo_cores"
	while IFS='|' read -r dir _ _; do
		case "$dir" in ''|'#'*) continue ;; esac
		if ! grep -q "^$dir|" "$repo_cores"; then echo "FAIL orphan core catalog system: $dir"; fail=1; fi
	done < "$here/../src/corelist.conf"
fi
# Configuration > Emulators settings catalog (coreopts.conf): four fields per line, plain option keys, and every core it
# names must be one the installer can list (a built-in core in cores.conf or an alternative in corelist.conf).
repo_opts="$here/../../../../board/rg-rotate/overlay/etc/galla/coreopts.conf"
if [ -f "$repo_opts" ] && [ -f "$repo_cores" ]; then
	while IFS='|' read -r ocore okey olabel ovals extra; do
		case "$ocore" in ''|'#'*) continue ;; esac
		if [ -n "$extra" ] || [ -z "$okey" ] || [ -z "$olabel" ] || [ -z "$ovals" ]; then echo "FAIL coreopts.conf malformed line: $ocore|$okey"; fail=1; continue; fi
		case "$okey" in *[!A-Za-z0-9_.-]*) echo "FAIL coreopts.conf bad key: $okey"; fail=1 ;; esac
		if ! grep -q "|$ocore|" "$repo_cores" && ! grep -q "|$ocore|" "$here/../src/corelist.conf"; then echo "FAIL coreopts.conf names an unknown core: $ocore"; fail=1; fi
	done < "$repo_opts"
	# Every libretro core GallaOS can run (built-in in cores.conf, alternative in corelist.conf) must have settings in the
	# catalog, so a newly added core is never left out of Configuration > Emulators. Cores with no libretro options at all
	# are listed here on purpose.
	no_opts=" fake08_libretro.so retro8_libretro.so "
	{ awk -F'|' '!/^#/ && NF>=4 && $4 !~ /^@/ {print $4}' "$repo_cores"; awk -F'|' '!/^#/ && NF>=3 {print $2}' "$here/../src/corelist.conf"; } | sort -u |
	while read -r kc; do
		case "$no_opts" in *" $kc "*) continue ;; esac
		grep -q "^$kc|" "$repo_opts" || echo "FAIL coreopts.conf has no settings for core: $kc"
	done >"$t/coreopts-missing"
	if [ -s "$t/coreopts-missing" ]; then cat "$t/coreopts-missing"; fail=1; fi
fi
if command -v curl >/dev/null 2>&1 && command -v unzip >/dev/null 2>&1 && command -v python3 >/dev/null 2>&1; then
	mkdir -p "$t/srv"
	python3 -c "import zipfile,sys; z=zipfile.ZipFile(sys.argv[1],'w'); z.writestr('nestopia_libretro.so','x'); z.close()" "$t/srv/nestopia_libretro.so.zip"
	CORE_URL="file://$t/srv" $c download nestopia_libretro.so; check "download ok" "$?" "0"
	check "download installs" "$(row nes nestopia_libretro.so)" "0|installed"
	CORE_URL="file://$t/srv" $c download quicknes_libretro.so 2>/dev/null; check "download missing fails" "$?" "5"
	check "no part files left" "$(ls "$t/roms/galla/cores" | grep -c part)" "0"
fi
[ $fail = 0 ] && echo "coreinst test: PASS" || { echo "coreinst test: FAIL"; exit 1; }
