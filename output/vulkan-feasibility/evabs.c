/* Print the absinfo of the pad's sticks (ABS_X/Y and ABS_RX/RY). */
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>

int main(int argc, char **argv) {
    const char *node = argc > 1 ? argv[1] : "/dev/input/event7";
    int fd = open(node, O_RDONLY | O_CLOEXEC);
    if (fd < 0) { perror(node); return 1; }
    const int axes[] = { ABS_X, ABS_Y, ABS_RX, ABS_RY };
    const char *names[] = { "ABS_X", "ABS_Y", "ABS_RX", "ABS_RY" };
    for (int i = 0; i < 4; i++) {
        struct input_absinfo ai;
        if (ioctl(fd, EVIOCGABS(axes[i]), &ai) != 0) { perror(names[i]); continue; }
        printf("%s min=%d max=%d value=%d fuzz=%d flat=%d\n",
               names[i], ai.minimum, ai.maximum, ai.value, ai.fuzz, ai.flat);
    }
    close(fd);
    return 0;
}
