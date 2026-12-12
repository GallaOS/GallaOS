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
 * Test mode, for the host test: galla-power -t <file-or-fifo> reads raw struct input_event records from it instead
 * of /dev/input, GALLA_POWER_SCRIPT replaces /usr/bin/galla-suspend and GALLA_POWER_MODE_FILE replaces
 * ROMS:/galla/powerbtn.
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
#define LOG_FILE       "/run/galla/power.log"
#define MAXDEV         16

struct dev { int fd; int raw; char name[24]; };
static struct dev devs[MAXDEV];
static int ndev;
static const char *feed;                       /* -t <path>: raw event feed instead of /dev/input */
static long ignore_until;                      /* ms: presses before this are dropped (debounce after a wake) */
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

static int scan(void)
{
	if (feed) {
		int fd = open(feed, O_RDWR | O_NONBLOCK | O_CLOEXEC);   /* O_RDWR: a FIFO never reports EOF */
		if (fd < 0) return 0;
		devs[0].fd = fd; devs[0].raw = 1; snprintf(devs[0].name, sizeof(devs[0].name), "feed");
		return 1;
	}
	int n = 0;
	for (int i = 0; i < 64 && n < MAXDEV; i++) {
		char path[32];
		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0) continue;
		if (has_key(fd, KEY_POWER) || has_key(fd, KEY_SLEEP)) {
			devs[n].fd = fd; devs[n].raw = 0;
			snprintf(devs[n].name, sizeof(devs[n].name), "event%d", i);
			enable_wakeup(devs[n].name);
			fprintf(stderr, "galla-power: power key on %s\n", path);
			n++;
		} else close(fd);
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

static int run(const char *arg)
{
	const char *sc = getenv("GALLA_POWER_SCRIPT");
	int st;
	pid_t p;
	if (!sc || !*sc) sc = SCRIPT_DEFAULT;
	p = fork();
	if (p < 0) return -1;
	if (!p) { execl(sc, sc, arg, (char *)NULL); _exit(127); }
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
}

static void on_press(void)
{
	int rc;
	if (now_ms() < ignore_until) return;
	if (!button_enabled()) return;

	if (state == SOFT) {                                   /* soft sleep: this press wakes it */
		fprintf(stderr, "galla-power: wake (soft)\n");
		run("post");
		state = AWAKE;
		settle();
		return;
	}

	fprintf(stderr, "galla-power: sleep\n");
	wait_release(1500);                                    /* the release edge must not wake the device again */
	rc = run("pre");
	if (rc == 3) { fprintf(stderr, "galla-power: busy, not sleeping\n"); ignore_until = now_ms() + 400; return; }
	if (rc != 0) { fprintf(stderr, "galla-power: pre failed (%d), undoing\n", rc); run("post"); ignore_until = now_ms() + 400; return; }
	rc = run("deep");                                      /* blocks for as long as the device sleeps */
	if (rc == 0) {
		fprintf(stderr, "galla-power: resumed\n");
		run("post");
		state = AWAKE;
	} else {
		fprintf(stderr, "galla-power: no deep suspend (%d), soft sleep until the next press\n", rc);
		state = SOFT;
	}
	settle();
}

int main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "-t")) feed = argv[2];
	else if (argc != 1) { fprintf(stderr, "usage: galla-power [-t <event-feed>]\n"); return 2; }

	mkdir("/run/galla", 0755);
	if (!feed && access("/run/galla", W_OK) == 0) (void)!freopen(LOG_FILE, "a", stderr);
	setvbuf(stderr, NULL, _IOLBF, 0);

	for (;;) {
		if (!ndev) {                                       /* the key's driver may probe late: keep looking */
			ndev = scan();
			if (!ndev) { sleep(2); continue; }
		}
		struct pollfd p[MAXDEV];
		int pressed = 0;
		for (int i = 0; i < ndev; i++) { p[i].fd = devs[i].fd; p[i].events = POLLIN; p[i].revents = 0; }
		if (poll(p, ndev, -1) <= 0) continue;
		for (int i = 0; i < ndev; i++) {
			struct input_event ev;
			if (p[i].revents & (POLLERR | POLLHUP | POLLNVAL)) { close(devs[i].fd); devs[i].fd = -1; continue; }
			if (!(p[i].revents & POLLIN)) continue;
			while (read(devs[i].fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev))
				if (ev.type == EV_KEY && ev.value == 1 && is_power_key(ev.code)) pressed = 1;
		}
		int k = 0;                                         /* drop devices that went away */
		for (int i = 0; i < ndev; i++) if (devs[i].fd >= 0) devs[k++] = devs[i];
		ndev = k;
		if (pressed) on_press();
	}
}
