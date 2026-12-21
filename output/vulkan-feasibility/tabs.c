#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <limits.h>
static int has_abs(int fd, int code) {
    unsigned long bits[ABS_MAX / (8 * sizeof(long)) + 1] = {0};
    if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(bits)), bits) != 0) return 0;
    return (bits[code / (8 * sizeof(long))] >> (code % (8 * sizeof(long)))) & 1;
}
int main(int c, char **v) {
    int fd = open(v[1], O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) { perror("open"); return 1; }
    printf("has53=%d has54=%d has0=%d\n", has_abs(fd, ABS_MT_POSITION_X), has_abs(fd, ABS_MT_POSITION_Y), has_abs(fd, ABS_X));
    struct input_absinfo ai;
    int r = ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ai);
    printf("EVIOCGABS(53) r=%d min=%d max=%d\n", r, ai.minimum, ai.maximum);
    r = ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ai);
    printf("EVIOCGABS(54) r=%d min=%d max=%d\n", r, ai.minimum, ai.maximum);
    return 0;
}
