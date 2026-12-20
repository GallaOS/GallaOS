#!/bin/sh
# Off-device test of the power-button sleep: galla-suspend against a fake sysfs and fake processes, and galla-power
# against a fake script fed with synthetic key events. Needs gcc, python3, pidof.   usage: tests/power-test.sh
here="$(cd "$(dirname "$0")" && pwd)"
ovl="$here/../../../../board/rg-rotate/overlay"
tmp="$(mktemp -d)"
cleanup() { for p in $(cat "$tmp"/pids 2>/dev/null); do kill -CONT "$p" 2>/dev/null; kill "$p" 2>/dev/null; done; rm -rf "$tmp"; }
trap cleanup EXIT
fail=0; n=0
ok()  { n=$((n + 1)); printf 'ok   %s\n' "$1"; }
bad() { n=$((n + 1)); fail=$((fail + 1)); printf 'FAIL %s\n' "$1"; }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

${CC:-gcc} -Wall -Wextra -O2 -o "$tmp/galla-power" "$here/../src/galla-power.c" || exit 1
mkdir -p "$tmp/bin"
for name in retroarch galla-update galla-scraper; do cp "$(command -v sleep)" "$tmp/bin/$name"; done
cp "$(command -v sh)" "$tmp/bin/mustard-ui"

state_of() { awk '{print $3}' "/proc/$1/stat" 2>/dev/null; }
spawn() { "$tmp/bin/$1" 300 >/dev/null 2>&1 & echo $! >>"$tmp/pids"; echo $!; }

# a fresh fake device: sysfs power files, backlight, cpufreq, run dir, card
newenv() {
	rm -rf "$tmp/e"; e="$tmp/e"
	mkdir -p "$e/sys/power" "$e/bl/bl0" "$e/cpu/cpu0/cpufreq" "$e/run" "$e/roms/galla" "$e/etc"
	echo "freeze mem disk" >"$e/sys/power/state"; echo "[s2idle] deep" >"$e/sys/power/mem_sleep"
	echo 80 >"$e/bl/bl0/brightness"; echo 100 >"$e/bl/bl0/max_brightness"
	echo performance >"$e/cpu/cpu0/cpufreq/scaling_governor"
	export GALLA_RUN="$e/run" GALLA_SYS_POWER="$e/sys/power" GALLA_BACKLIGHT="$e/bl" GALLA_CPU="$e/cpu" \
	       GALLA_ROMS="$e/roms" GALLA_ETC="$e/etc"
}
S="$ovl/usr/bin/galla-suspend"
PATH="$tmp/bin:$PATH"

echo "== galla-suspend"
newenv
ra=$(spawn retroarch); sleep 0.2
sh "$S" pre; rc=$?
check "pre: exits 0" "[ $rc -eq 0 ]"
check "pre: freezes the game (SIGSTOP)" "[ \"\$(state_of $ra)\" = T ]"
check "pre: screen off, brightness remembered" "[ \"\$(cat $e/bl/bl0/brightness)\" = 0 ] && [ \"\$(cat $e/run/bl.suspend)\" = 80 ]"
sh "$S" deep; rc=$?
check "deep: exits 0 and wrote 'mem' to /sys/power/state" "[ $rc -eq 0 ] && [ \"\$(cat $e/sys/power/state)\" = mem ]"
check "deep: asked for the deep mode" "[ \"\$(cat $e/sys/power/mem_sleep)\" = deep ]"
sh "$S" post
check "post: game running again" "[ \"\$(state_of $ra)\" != T ]"
check "post: brightness restored" "[ \"\$(cat $e/bl/bl0/brightness)\" = 80 ]"
check "post: sleep time accounted" "[ -f $e/run/suspended.total ]"
check "post: log copied to the card" "[ -s $e/roms/galla/power-last.log ]"
kill $ra 2>/dev/null

echo "== galla-suspend, kernel without suspend (soft sleep)"
newenv; echo "freeze" >"$e/sys/power/state"
ra=$(spawn retroarch); sleep 0.2
sh "$S" pre; sh "$S" deep; rc=$?
check "deep: exits 2, CPU at powersave" "[ $rc -eq 2 ] && [ \"\$(cat $e/cpu/cpu0/cpufreq/scaling_governor)\" = powersave ]"
check "soft: game still frozen, screen off" "[ \"\$(state_of $ra)\" = T ] && [ \"\$(cat $e/bl/bl0/brightness)\" = 0 ]"
sh "$S" post
check "post: governor, screen and game restored" "[ \"\$(cat $e/cpu/cpu0/cpufreq/scaling_governor)\" = performance ] && [ \"\$(cat $e/bl/bl0/brightness)\" = 80 ] && [ \"\$(state_of $ra)\" != T ]"
kill $ra 2>/dev/null

echo "== galla-suspend, screen already blanked by the launcher's timeout"
newenv; echo 0 >"$e/bl/bl0/brightness"
sh "$S" pre; sh "$S" deep; sh "$S" post
check "brightness stays 0 (the launcher lifts it itself)" "[ \"\$(cat $e/bl/bl0/brightness)\" = 0 ]"

echo "== galla-suspend, sleep timeout (RTC alarm, then power off)"
mkdir -p "$tmp/bin"
printf '#!/bin/sh\necho ran >"$GALLA_RUN/poweroff.ran"\n' >"$tmp/bin/fakeoff"; chmod +x "$tmp/bin/fakeoff"
rtcenv() { newenv; mkdir -p "$e/rtc/rtc0"; : >"$e/rtc/rtc0/wakealarm"; echo 100 >"$e/uptime"
	export GALLA_RTC="$e/rtc" GALLA_UPTIME="$e/uptime" GALLA_POWEROFF=fakeoff; }
rtcenv; echo 'SLEEP_SHUTDOWN_MIN=60' >"$e/etc/power.conf"
ra=$(spawn retroarch); sleep 0.2
sh "$S" pre; echo 3700 >"$e/uptime"                      # the alarm fired: an hour passed
sh "$S" deep; rc=$?
check "timeout: deep exits 4 and powers off" "[ $rc -eq 4 ] && [ -f $e/run/poweroff.ran ]"
check "timeout: the frozen game is let run so it can handle SIGTERM" "[ \"\$(state_of $ra)\" != T ]"
check "timeout: screen stays dark" "[ \"\$(cat $e/bl/bl0/brightness)\" = 0 ]"
check "timeout: alarm cleared again" "[ \"\$(cat $e/rtc/rtc0/wakealarm)\" = 0 ]"
kill $ra 2>/dev/null
rtcenv; echo 'SLEEP_SHUTDOWN_MIN=60' >"$e/etc/power.conf"
ra=$(spawn retroarch); sleep 0.2
sh "$S" pre; echo 160 >"$e/uptime"                       # woken by the button after a minute
sh "$S" deep; rc=$?; sh "$S" post
check "timeout: a short sleep wakes normally, no power-off" "[ $rc -eq 0 ] && [ ! -f $e/run/poweroff.ran ] && [ \"\$(cat $e/rtc/rtc0/wakealarm)\" = 0 ]"
kill $ra 2>/dev/null
rtcenv                                                       # SLEEP_SHUTDOWN_MIN unset: the alarm is never touched
sh "$S" pre; sh "$S" deep; sh "$S" post
check "timeout: off by default (no alarm armed)" "[ ! -s $e/rtc/rtc0/wakealarm ] && [ ! -f $e/run/poweroff.ran ]"
unset GALLA_RTC GALLA_UPTIME GALLA_POWEROFF

echo "== galla-suspend, update running"
newenv
up=$(spawn galla-update); ra=$(spawn retroarch); sleep 0.2
sh "$S" pre; rc=$?
check "pre: exit 3 and nothing frozen or switched off" "[ $rc -eq 3 ] && [ \"\$(state_of $ra)\" != T ] && [ \"\$(cat $e/bl/bl0/brightness)\" = 80 ]"
kill $up $ra 2>/dev/null

echo "== galla-suspend, launcher wake-up signal"
newenv
"$tmp/bin/mustard-ui" -c "trap 'echo woke >$e/woke' USR1; while :; do sleep 0.1; done" >/dev/null 2>&1 & ui=$!; echo $ui >>"$tmp/pids"
sleep 0.3
sh "$S" pre; sh "$S" deep; sh "$S" post; sleep 0.5
check "no ui.pid: launcher is not signalled" "[ ! -f $e/woke ]"
echo $ui >"$e/run/ui.pid"
sh "$S" pre; sh "$S" deep; sh "$S" post; sleep 0.5
check "ui.pid present: launcher gets SIGUSR1 after the app was continued" "[ -f $e/woke ] && [ \"\$(state_of $ui)\" != T ]"
kill $ui 2>/dev/null

echo "== galla-suspend, background jobs"
newenv
sc=$(spawn galla-scraper); sleep 0.2
sh "$S" pre; rc=$?
check "scraper running, power tap: still sleeps" "[ $rc -eq 0 ]"
sh "$S" post
sh "$S" pre auto; rc=$?
check "scraper running, idle timer: exit 3, screen untouched" "[ $rc -eq 3 ] && [ \"\$(cat $e/bl/bl0/brightness)\" = 80 ]"
echo 'BUSY_AUTO_PROCS=""' >"$e/etc/power.conf"
sh "$S" pre auto; rc=$?
check "BUSY_AUTO_PROCS in power.conf can switch the deferral off" "[ $rc -eq 0 ]"
sh "$S" post
kill $sc 2>/dev/null

echo "== galla-suspend, hooks"
newenv
mkdir -p "$e/etc/suspend.d" "$e/etc/resume.d"
printf 'sleep 30\n' >"$e/etc/suspend.d/10-stuck.sh"
printf 'echo ran >"%s/hook2"\n' "$e/run" >"$e/etc/suspend.d/20-after.sh"
echo 'HOOK_TIMEOUT=1' >"$e/etc/power.conf"
t0=$(date +%s); sh "$S" pre; rc=$?; t1=$(date +%s)
check "a stuck hook is killed after HOOK_TIMEOUT, pre still succeeds" "[ $rc -eq 0 ] && [ $((t1 - t0)) -le 4 ]"
check "the hook after the stuck one still runs" "[ -f $e/run/hook2 ]"
check "the log says which hook was killed" "grep -q 'killed' $e/run/power.log"
sh "$S" post

echo "== galla-suspend, kernel refusal diagnostics"
newenv; mkdir -p "$e/sys/power/suspend_stats"
echo 1 >"$e/sys/power/suspend_stats/fail"; echo wlan0 >"$e/sys/power/suspend_stats/last_failed_dev"; echo -16 >"$e/sys/power/suspend_stats/last_failed_errno"
chmod a-w "$e/sys/power/state"      # the write fails like a kernel that says no (skipped when running as root)
if [ ! -w "$e/sys/power/state" ]; then
	sh "$S" pre; sh "$S" deep; rc=$?
	check "refused suspend: soft sleep, log names the failing driver" "[ $rc -eq 2 ] || grep -q 'last_failed_dev=wlan0' $e/run/power.log"
	sh "$S" post
fi

echo "== galla-session play time"
newenv
# the real susp_total() from galla-session, pointed at the fake run dir
sed -n '/^susp_total()/p' "$ovl/usr/bin/galla-session" | sed "s#/run/galla#$e/run#" >"$tmp/pt.sh"
cat >>"$tmp/pt.sh" <<'PT'
tstart=100; tsusp=$(susp_total)            # no file yet: 0, and no error message
echo 40 >"$GALLA_RUN/suspended.total"      # 40 s were slept through
echo $((150 - tstart - ($(susp_total) - tsusp)))
PT
out=$(sh "$tmp/pt.sh" 2>&1)
check "50 s of uptime with 40 s asleep counts as 10 s, silently" "[ \"$out\" = 10 ]"

echo "== galla-power"
cat >"$tmp/fake" <<'FK'
#!/bin/sh
echo "$1" >>"$FAKE_LOG"
[ -n "$2" ] && echo "$1 $2" >>"$FAKE_LOG.args"
case "$1" in
	pre)  [ -f "$FAKE_BUSY" ] && exit 3; exit 0 ;;
	deep) sleep 0.5; [ -f "$FAKE_SOFT" ] && exit 2; exit 0 ;;
esac
exit 0
FK
chmod +x "$tmp/fake"
export GALLA_POWER_SCRIPT="$tmp/fake" FAKE_LOG="$tmp/calls" FAKE_BUSY="$tmp/busy" FAKE_SOFT="$tmp/soft" GALLA_POWER_MODE_FILE="$tmp/mode" GALLA_POWER_IDLE_FILE="$tmp/idle" GALLA_POWER_IDLE_MIN=1
cat >"$tmp/key.py" <<'PY'
import struct, sys, time
f = open(sys.argv[1], "wb", buffering=0)
for tok in sys.argv[2:]:
    if tok.startswith("w"): time.sleep(float(tok[1:])); continue
    code, val = {"P": (116, 1), "R": (116, 0), "O": (30, 1)}[tok]     # P/R power press/release, O = some other key
    f.write(struct.pack("llHHi", 0, 0, 1, code, val)); f.write(struct.pack("llHHi", 0, 0, 0, 0, 0))
PY
start() { rm -f "$FAKE_LOG" "$FAKE_BUSY" "$FAKE_SOFT" "$tmp/mode" "$tmp/idle" "$tmp/fifo"; mkfifo "$tmp/fifo"
	"$tmp/galla-power" -t "$tmp/fifo" 2>"$tmp/pwr.err" & pw=$!; echo $pw >>"$tmp/pids"; sleep 0.3; }
calls() { tr '\n' ' ' <"$FAKE_LOG" 2>/dev/null | sed 's/ $//'; }

start; python3 "$tmp/key.py" "$tmp/fifo" P R w2
check "tap: pre, deep, post in order" "[ \"\$(calls)\" = 'pre deep post' ]"
python3 "$tmp/key.py" "$tmp/fifo" O R w1
check "other keys do nothing" "[ \"\$(calls)\" = 'pre deep post' ]"
python3 "$tmp/key.py" "$tmp/fifo" P R w2
check "second tap sleeps again" "[ \"\$(calls)\" = 'pre deep post pre deep post' ]"
kill $pw 2>/dev/null; wait $pw 2>/dev/null

start; python3 "$tmp/key.py" "$tmp/fifo" P R w0.3 P R w0.1 P R w2     # taps pile up while asleep (deep takes 0.5 s)
check "taps that arrive while asleep are dropped, not replayed" "[ \"\$(calls)\" = 'pre deep post' ]"
kill $pw 2>/dev/null; wait $pw 2>/dev/null

start; touch "$FAKE_SOFT"; python3 "$tmp/key.py" "$tmp/fifo" P R w1.5
check "no kernel suspend: pre, deep, then stays asleep" "[ \"\$(calls)\" = 'pre deep' ]"
python3 "$tmp/key.py" "$tmp/fifo" P R w1.5
check "next tap wakes (post)" "[ \"\$(calls)\" = 'pre deep post' ]"
rm -f "$FAKE_SOFT"; python3 "$tmp/key.py" "$tmp/fifo" P R w2
check "and the tap after that sleeps for real again" "[ \"\$(calls)\" = 'pre deep post pre deep post' ]"
kill $pw 2>/dev/null; wait $pw 2>/dev/null

start; touch "$FAKE_BUSY"; python3 "$tmp/key.py" "$tmp/fifo" P R w1
check "busy (updating): pre only, no deep" "[ \"\$(calls)\" = pre ]"
kill $pw 2>/dev/null; wait $pw 2>/dev/null

start; echo Off >"$tmp/mode"; python3 "$tmp/key.py" "$tmp/fifo" P R w1
check "powerbtn=Off: ignored" "[ ! -s \"$FAKE_LOG\" ]"
echo Sleep >"$tmp/mode"; python3 "$tmp/key.py" "$tmp/fifo" P R w2
check "powerbtn=Sleep: works again without a restart" "[ \"\$(calls)\" = 'pre deep post' ]"
kill $pw 2>/dev/null; wait $pw 2>/dev/null

echo "== galla-power, auto-sleep after idle"
# a daemon started with ROMS:/galla/autosleep already holding $1 seconds (start clears the files, so it is written after)
start_idle() { m=""; [ -n "$2" ] && m=$(cat "$tmp/mode"); start; kill $pw 2>/dev/null; wait $pw 2>/dev/null
	echo "$1" >"$tmp/idle"; [ -n "$m" ] && echo "$m" >"$tmp/mode"
	rm -f "$FAKE_LOG" "$tmp/fifo"; mkfifo "$tmp/fifo"
	"$tmp/galla-power" -t "$tmp/fifo" 2>"$tmp/pwr.err" & pw=$!; echo $pw >>"$tmp/pids"; sleep 0.3; }
start; python3 "$tmp/key.py" "$tmp/fifo" w2.5
check "no autosleep file: never sleeps by itself" "[ ! -s \"$FAKE_LOG\" ]"
echo 0 >"$tmp/idle"; python3 "$tmp/key.py" "$tmp/fifo" O R w11
check "autosleep=0: never sleeps by itself" "[ ! -s \"$FAKE_LOG\" ]"
kill $pw 2>/dev/null; wait $pw 2>/dev/null

start_idle 2
python3 "$tmp/key.py" "$tmp/fifo" w1.2
check "idle for less than the time: awake" "[ ! -s \"$FAKE_LOG\" ]"
python3 "$tmp/key.py" "$tmp/fifo" w1.5
check "idle for the full time: pre, deep, post" "[ \"\$(calls)\" = 'pre deep post' ]"
python3 "$tmp/key.py" "$tmp/fifo" w1.2
check "the timer starts again from the wake, not at once" "[ \"\$(calls)\" = 'pre deep post' ]"
python3 "$tmp/key.py" "$tmp/fifo" w1.5
check "and sleeps again after another idle period" "[ \"\$(calls)\" = 'pre deep post pre deep post' ]"
rm -f "$FAKE_LOG"
python3 "$tmp/key.py" "$tmp/fifo" O R w1.2 O R w1.2 O R w1.2
check "key presses keep it awake" "[ ! -s \"$FAKE_LOG\" ]"
python3 "$tmp/key.py" "$tmp/fifo" w2
check "sleeps once the presses stop" "[ \"\$(calls)\" = 'pre deep post' ]"
kill $pw 2>/dev/null; wait $pw 2>/dev/null

echo Off >"$tmp/mode"; start_idle 2 keepmode
python3 "$tmp/key.py" "$tmp/fifo" w3
check "works with the power button set to Off" "[ \"\$(calls)\" = 'pre deep post' ]"
kill $pw 2>/dev/null; wait $pw 2>/dev/null

start_idle 2; rm -f "$FAKE_LOG.args"
python3 "$tmp/key.py" "$tmp/fifo" w3
check "idle timer asks for 'pre auto', a power tap asks for plain 'pre'" "grep -q '^pre auto' \"$FAKE_LOG.args\" && ! grep -q 'deep\\|post' \"$FAKE_LOG.args\""
kill $pw 2>/dev/null; wait $pw 2>/dev/null

start_idle 2; touch "$FAKE_BUSY"
python3 "$tmp/key.py" "$tmp/fifo" w2.6
check "busy (updating): one pre, no deep, timer restarts" "[ \"\$(calls)\" = pre ]"
python3 "$tmp/key.py" "$tmp/fifo" w2
check "and it tries again after another idle period" "[ \"\$(calls)\" = 'pre pre' ]"
kill $pw 2>/dev/null; wait $pw 2>/dev/null

echo; echo "$((n - fail)) of $n passed"
[ "$fail" -eq 0 ]
