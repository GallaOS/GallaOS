/* galla-watchdog: feeds the hardware watchdogs every 2 s so a hung system resets instead of freezing.
 *
 * Power-button sleep (galla-suspend): SIGUSR1 stops feeding and closes the devices with the "magic close" character,
 * so the watchdog does not reset the device while it sleeps; SIGUSR2 opens and feeds them again. If a watchdog node
 * is missing it is retried every round, so a late-probing driver is picked up too. */
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static volatile sig_atomic_t paused;

static void on_pause(int s)  { (void)s; paused = 1; }
static void on_resume(int s) { (void)s; paused = 0; }

int main(void)
{
	int wd[2] = { -1, -1 };
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));              /* no SA_RESTART: the signal cuts the sleep short */
	sa.sa_handler = on_pause;  sigaction(SIGUSR1, &sa, NULL);
	sa.sa_handler = on_resume; sigaction(SIGUSR2, &sa, NULL);

	for (;;) {
		for (int i = 0; i < 2; i++) {
			if (paused) {
				if (wd[i] >= 0) { (void)!write(wd[i], "V", 1); close(wd[i]); wd[i] = -1; }
				continue;
			}
			if (wd[i] < 0) {
				char p[24];
				snprintf(p, sizeof(p), "/dev/watchdog%d", i);
				wd[i] = open(p, O_WRONLY);
			}
			if (wd[i] >= 0)
				(void)!write(wd[i], "x", 1);
		}
		sleep(2);
	}
}
