/*
 * galla-power: the power button puts the device to sleep, the next press wakes it (like the Steam Deck).
 *
 * Watches every input device that can send KEY_POWER (the Rotate's power key is not on the serial pad, so it is
 * found by capability, not by name). A tap while awake runs the sleep sequence in /usr/bin/galla-suspend:
 *
 *   galla-suspend pre    freeze the running game/launcher, flush the card, screen off
 *   galla-suspend deep   suspend-to-RAM; returns once the device has been woken again
 *   galla-suspend post   screen on, unfreeze everything
 *
 * If the kernel cannot suspend ("deep" fails) the device stays in a soft sleep (game frozen, screen off, CPU at its
 * lowest clock) and the next tap runs "post". Either way the game continues exactly where it was.
 *
 * Details that matter on real hardware:
 *  - the press that starts the sleep is waited out (key up) before suspending, or its release edge would wake the
 *    device again at once; the press that wakes it is waited out and its queued events dropped, or it would put the
 *    device straight back to sleep;
 *  - the key's input device (and its parents in sysfs) get power/wakeup = enabled, so the key can wake the SoC;
 *  - ROMS:/galla/powerbtn containing "off" turns the button into a no-op (Configuration > Power).
 *
 * Auto-sleep: ROMS:/galla/autosleep holds a number of seconds (Configuration > Power > Auto-sleep after idle; missing,
 * 0 or under 10 = never). When that long has passed without a key event on any input device (gamepad, launcher keys,
 * Bluetooth pads: they are all watched, so it works inside a game too) the same sleep sequence as a button tap runs.
 * The file is read again after every key event and at least every 10 s, so a change applies at once or within
 * seconds. It works whatever the power button is set to. If the sleep is refused because an update is running (or, for
 * the timer only, a scrape or core install: it runs "galla-suspend pre auto"), the idle timer starts over.
 *
 * Test mode, for the host test: galla-power -t <file-or-fifo> reads raw struct input_event records from it instead
 * of /dev/input, GALLA_POWER_SCRIPT replaces /usr/bin/galla-suspend, GALLA_POWER_MODE_FILE replaces
 * ROMS:/galla/powerbtn, GALLA_POWER_IDLE_FILE replaces ROMS:/galla/autosleep and GALLA_POWER_IDLE_MIN the shortest
 * accepted auto-sleep time (seconds).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SCRIPT_DEFAULT "/usr/bin/galla-suspend"
#define MODE_FILE      "/mnt/ROMS/galla/powerbtn"
#define IDLE_FILE      "/mnt/ROMS/galla/autosleep"
#define IDLE_MIN       10                      /* seconds: anything shorter counts as "never" */
#define IDLE_MAX       86400
#define LOG_FILE       "/run/galla/power.log"
#define MAXDEV         32
#define RESCAN_MS      10000                   /* look for new input devices (Bluetooth pads) this often */

struct dev { int fd; int raw; int idx; char name[24]; };
static struct dev devs[MAXDEV];
static int ndev;
static const char *feed;                       /* -t <path>: raw event feed instead of /dev/input */
static long ignore_until;                      /* ms: presses before this are dropped (debounce after a wake) */
static long last_act;                          /* ms: last key event on any input device (auto-sleep) */
static long last_scan;                         /* ms: when the input devices were last looked for */
enum { AWAKE, SOFT };
static int state = AWAKE;

static long now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static int is_power_key(int code) { return code == KEY_POWER || code == KEY_SLEEP; }

static int has_key(int fd, int code)
{
	unsigned char bits[KEY_MAX / 8 + 1];
	memset(bits, 0, sizeof(bits));
	if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits) < 0) return 0;
	return bits[code / 8] & (1 << (code % 8));
}

/* Let the key wake the SoC: power/wakeup = enabled on the input device and the few parents above it
 * (gpio-keys / PMIC key node). Files that do not exist are skipped; a kernel without wakeup support ignores this. */
static void enable_wakeup(const char *evname)
{
	char p[PATH_MAX], dir[PATH_MAX];
	snprintf(p, sizeof(p), "/sys/class/input/%s/device", evname);
	if (!realpath(p, dir)) return;
	for (int i = 0; i < 3 && strlen(dir) > strlen("/sys/devices"); i++) {
		char w[PATH_MAX + 16];
		int fd;
		snprintf(w, sizeof(w), "%s/power/wakeup", dir);
		if ((fd = open(w, O_WRONLY)) >= 0) { (void)!write(fd, "enabled", 7); close(fd); }
		char *s = strrchr(dir, '/');
		if (!s || s == dir) break;
		*s = 0;
	}
}

static int has_type(int fd, int type)
{
	unsigned char bits[EV_MAX / 8 + 1];
	memset(bits, 0, sizeof(bits));
	if (ioctl(fd, EVIOCGBIT(0, sizeof(bits)), bits) < 0) return 0;
	return bits[type / 8] & (1 << (type % 8));
}

static int is_open(int idx)
{
	for (int i = 0; i < ndev; i++) if (devs[i].idx == idx) return 1;
	return 0;
}

/* Opens every input device that can send keys (the power key, gamepads, the launcher's keys): the power key starts the
 * sleep, any key counts as activity for the auto-sleep timer. Devices already open are skipped, so this can be run
 * again to pick up late ones (the power key's driver, a Bluetooth pad). Returns how many devices are open. */
static int scan(void)
{
	last_scan = now_ms();
	if (feed) {
		if (ndev) return ndev;
		int fd = open(feed, O_RDWR | O_NONBLOCK | O_CLOEXEC);   /* O_RDWR: a FIFO never reports EOF */
		if (fd < 0) return 0;
		devs[0].fd = fd; devs[0].raw = 1; devs[0].idx = 0; snprintf(devs[0].name, sizeof(devs[0].name), "feed");
		return 1;
	}
	int n = ndev;
	for (int i = 0; i < 64 && n < MAXDEV; i++) {
		char path[32];
		if (is_open(i)) continue;
		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0) continue;
		if (!has_type(fd, EV_KEY)) { close(fd); continue; }
		devs[n].fd = fd; devs[n].raw = 0; devs[n].idx = i;
		snprintf(devs[n].name, sizeof(devs[n].name), "event%d", i);
		if (has_key(fd, KEY_POWER) || has_key(fd, KEY_SLEEP)) {
			enable_wakeup(devs[n].name);
			fprintf(stderr, "galla-power: power key on %s\n", path);
		}
		n++;
	}
	return n;
}

static int any_key_down(void)
{
	for (int i = 0; i < ndev; i++) {
		unsigned char keys[KEY_MAX / 8 + 1];
		if (devs[i].raw) continue;
		memset(keys, 0, sizeof(keys));
		if (ioctl(devs[i].fd, EVIOCGKEY(sizeof(keys)), keys) < 0) continue;
		if ((keys[KEY_POWER / 8] & (1 << (KEY_POWER % 8))) || (keys[KEY_SLEEP / 8] & (1 << (KEY_SLEEP % 8)))) return 1;
	}
	return 0;
}

static void wait_release(int max_ms)
{
	for (int t = 0; t < max_ms && any_key_down(); t += 20) usleep(20000);
}

static void drain(void)
{
	struct input_event ev;
	for (int i = 0; i < ndev; i++)
		while (read(devs[i].fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) ;
}

/* the button can be switched off from Configuration > Power (ROMS:/galla/powerbtn); anything but off/none/0/ignore = on */
static int button_enabled(void)
{
	char v[32] = "";
	const char *mf = getenv("GALLA_POWER_MODE_FILE");
	FILE *f = fopen(mf && *mf ? mf : MODE_FILE, "r");
	if (f) { if (!fgets(v, sizeof(v), f)) v[0] = 0; fclose(f); }
	v[strcspn(v, "\r\n ")] = 0;
	return strcasecmp(v, "off") && strcasecmp(v, "none") && strcasecmp(v, "0") && strcasecmp(v, "ignore");
}

/* Configuration > Power > Auto-sleep after idle (ROMS:/galla/autosleep): seconds, 0 = never */
static long idle_ms(void)
{
	const char *f = getenv("GALLA_POWER_IDLE_FILE"), *m = getenv("GALLA_POWER_IDLE_MIN");
	long t = 0, min = m && *m ? atol(m) : IDLE_MIN;
	char v[16] = "";
	FILE *fp = fopen(f && *f ? f : IDLE_FILE, "r");
	if (fp) { if (fgets(v, sizeof(v), fp)) t = atol(v); fclose(fp); }
	if (min < 1) min = 1;
	if (t < min || t > IDLE_MAX) return 0;
	return t * 1000L;
}

static int run(const char *arg, const char *arg2)
{
	const char *sc = getenv("GALLA_POWER_SCRIPT");
	int st;
	pid_t p;
	if (!sc || !*sc) sc = SCRIPT_DEFAULT;
	p = fork();
	if (p < 0) return -1;
	if (!p) { execl(sc, sc, arg, arg2, (char *)NULL); _exit(127); }
	while (waitpid(p, &st, 0) < 0)
		if (errno != EINTR) return -1;
	return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* after a wake: wait for the waking press to be released, then throw away whatever queued up while asleep */
static void settle(void)
{
	wait_release(5000);
	usleep(300000);
	drain();
	ignore_until = now_ms() + 400;
	last_act = now_ms();                                   /* the idle time starts again from the wake */
}

/* the sleep sequence, for a power tap and for the idle timer alike */
static void sleep_now(int automatic)
{
	int rc;
	wait_release(1500);                                    /* the release edge must not wake the device again */
	rc = run("pre", automatic ? "auto" : NULL);
	if (rc == 3) {
		fprintf(stderr, "galla-power: busy, not sleeping\n");
		ignore_until = now_ms() + 400; last_act = now_ms(); return;
	}
	if (rc != 0) {
		fprintf(stderr, "galla-power: pre failed (%d), undoing\n", rc);
		run("post", NULL); ignore_until = now_ms() + 400; last_act = now_ms(); return;
	}
	rc = run("deep", NULL);                                      /* blocks for as long as the device sleeps */
	if (rc == 0) {
		fprintf(stderr, "galla-power: resumed\n");
		run("post", NULL);
		state = AWAKE;
	} else if (rc == 4) {                                       /* slept past SLEEP_SHUTDOWN_MIN: galla-suspend has started a power-off, do not wake the screen */
		fprintf(stderr, "galla-power: sleep timeout, powering off\n");
		state = SOFT;
	} else {
		fprintf(stderr, "galla-power: no deep suspend (%d), soft sleep until the next press\n", rc);
		state = SOFT;
	}
	settle();
}

static void on_press(void)
{
	if (now_ms() < ignore_until) return;
	if (!button_enabled()) return;

	if (state == SOFT) {                                   /* soft sleep: this press wakes it */
		fprintf(stderr, "galla-power: wake (soft)\n");
		run("post", NULL);
		state = AWAKE;
		settle();
		return;
	}

	fprintf(stderr, "galla-power: sleep\n");
	sleep_now(0);
}

int main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "-t")) feed = argv[2];
	else if (argc != 1) { fprintf(stderr, "usage: galla-power [-t <event-feed>]\n"); return 2; }

	mkdir("/run/galla", 0755);
	if (!feed && access("/run/galla", W_OK) == 0) (void)!freopen(LOG_FILE, "a", stderr);
	setvbuf(stderr, NULL, _IOLBF, 0);

	last_act = now_ms();
	for (;;) {
		if (!ndev || now_ms() - last_scan >= RESCAN_MS) {  /* a driver may probe late, and pads come and go: keep looking */
			ndev = scan();
			if (!ndev) { sleep(2); continue; }
		}
		long idle = state == AWAKE ? idle_ms() : 0, wait = RESCAN_MS;
		if (idle) {
			long left = last_act + idle - now_ms();
			if (left <= 0) {
				fprintf(stderr, "galla-power: idle for %ld s, sleep\n", idle / 1000);
				sleep_now(1);
				continue;
			}
			if (left < wait) wait = left;
		}
		struct pollfd p[MAXDEV];
		int pressed = 0;
		for (int i = 0; i < ndev; i++) { p[i].fd = devs[i].fd; p[i].events = POLLIN; p[i].revents = 0; }
		if (poll(p, ndev, (int)wait) <= 0) continue;
		for (int i = 0; i < ndev; i++) {
			struct input_event ev;
			if (p[i].revents & (POLLERR | POLLHUP | POLLNVAL)) { close(devs[i].fd); devs[i].fd = -1; continue; }
			if (!(p[i].revents & POLLIN)) continue;
			while (read(devs[i].fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev))
				if (ev.type == EV_KEY) {
					last_act = now_ms();                   /* any key, press or release, on any device */
					if (ev.value == 1 && is_power_key(ev.code)) pressed = 1;
				}
		}
		int k = 0;                                         /* drop devices that went away */
		for (int i = 0; i < ndev; i++) if (devs[i].fd >= 0) devs[k++] = devs[i];
		ndev = k;
		if (pressed) on_press();
	}
}
