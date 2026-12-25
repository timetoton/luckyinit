#include <fcntl.h>
#include <linux/input.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void) {
    int fd = -1;
    char path[64], phys[128];

    for (int i = 0; i < 32; i++) {
        snprintf(path, sizeof(path), "/sys/class/input/event%d/device/phys", i);
        int pfd = open(path, O_RDONLY);
        if (pfd >= 0) {
            ssize_t len = read(pfd, phys, sizeof(phys) - 1);
            close(pfd);
            if (len > 0) {
                phys[len] = '\0';
                if (strstr(phys, "LNXPWRBN")) {
                    snprintf(path, sizeof(path), "/dev/input/event%d", i);
                    fd = open(path, O_RDONLY);
                    if (fd >= 0) break;
                }
            }
        }
    }

    if (fd < 0) return 1;

    struct input_event ev;
    while (read(fd, &ev, sizeof(ev)) == sizeof(ev)) {
        if (ev.type == EV_KEY && ev.code == KEY_POWER && ev.value == 1) {
            kill(1, SIGUSR1);
            break;
        }
    }

    close(fd);
    return 0;
}

