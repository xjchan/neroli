/* Inspect the touchscreens: name, ABS bits, MT ranges, current values. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>

static void show(int fd, const char *node) {
    char name[128] = "";
    unsigned long abs[ABS_MAX / (8 * sizeof(long)) + 1] = {0};
    unsigned long keys[KEY_MAX / (8 * sizeof(long)) + 1] = {0};
    ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs);
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
    int mt = (abs[ABS_MT_POSITION_X / (8 * sizeof(long))] >> (ABS_MT_POSITION_X % (8 * sizeof(long)))) & 1;
    int ax = (abs[ABS_X / (8 * sizeof(long))] >> (ABS_X % (8 * sizeof(long)))) & 1;
    int touch = (keys[BTN_TOUCH / (8 * sizeof(long))] >> (BTN_TOUCH % (8 * sizeof(long)))) & 1;
    printf("%s name=%s mt=%d absx=%d btntouch=%d\n", node, name, mt, ax, touch);
    for (int code = 0; code <= ABS_MAX; code++) {
        if (!((abs[code / (8 * sizeof(long))] >> (code % (8 * sizeof(long)))) & 1)) continue;
        struct input_absinfo ai;
        if (ioctl(fd, EVIOCGABS(code), &ai) != 0) continue;
        printf("  code %d min=%d max=%d value=%d\n", code, ai.minimum, ai.maximum, ai.value);
    }
}

int main(void) {
    for (int i = 0; i < 32; i++) {
        char node[64];
        snprintf(node, sizeof(node), "/dev/input/event%d", i);
        int fd = open(node, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        show(fd, node);
        close(fd);
    }
    return 0;
}
