/* A virtual multitouch screen for testing the frontend's touch input: it
 * prints its /dev/input/event node, presses at (320,240), moves to (400,300)
 * and lifts. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/ioctl.h>
#include <linux/uinput.h>

static void emit(int fd, int type, int code, int value) {
    struct input_event ev = {.type = type, .code = code, .value = value};
    write(fd, &ev, sizeof(ev));
}

static const char *find_node(void) {
    static char node[64];
    for (int i = 0; i < 32; i++) {
        char path[96], name[128] = "";
        snprintf(path, sizeof(path), "/sys/class/input/event%d/device/name", i);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        fgets(name, sizeof(name), f);
        fclose(f);
        if (strstr(name, "azahar-test-touch")) {
            snprintf(node, sizeof(node), "/dev/input/event%d", i);
            return node;
        }
    }
    return NULL;
}

int main(int argc, char **argv) {
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) { perror("uinput"); return 1; }
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_KEYBIT, BTN_TOUCH);
    ioctl(fd, UI_SET_ABSBIT, ABS_MT_SLOT);
    ioctl(fd, UI_SET_ABSBIT, ABS_MT_TRACKING_ID);
    ioctl(fd, UI_SET_ABSBIT, ABS_MT_POSITION_X);
    ioctl(fd, UI_SET_ABSBIT, ABS_MT_POSITION_Y);
    struct uinput_abs_setup abs;
    memset(&abs, 0, sizeof(abs));
    abs.absinfo.maximum = 65535;
    abs.code = ABS_MT_SLOT; ioctl(fd, UI_ABS_SETUP, &abs);
    abs.code = ABS_MT_TRACKING_ID; ioctl(fd, UI_ABS_SETUP, &abs);
    abs.absinfo.maximum = 639;
    abs.code = ABS_MT_POSITION_X; ioctl(fd, UI_ABS_SETUP, &abs);
    abs.absinfo.maximum = 479;
    abs.code = ABS_MT_POSITION_Y; ioctl(fd, UI_ABS_SETUP, &abs);
    struct uinput_setup setup;
    memset(&setup, 0, sizeof(setup));
    setup.id.bustype = BUS_USB;
    setup.id.vendor = 0x1234;
    setup.id.product = 0x5678;
    strcpy(setup.name, "azahar-test-touch");
    if (ioctl(fd, UI_DEV_SETUP, &setup) != 0 || ioctl(fd, UI_DEV_CREATE) != 0) {
        perror("uinput setup");
        return 1;
    }
    const int tap_x = argc > 2 ? atoi(argv[1]) : 320;
    const int tap_y = argc > 2 ? atoi(argv[2]) : 240;
    usleep(300000);
    const char *node = find_node();
    printf("%s\n", node ? node : "");
    fflush(stdout);
    sleep(7);
    emit(fd, EV_ABS, ABS_MT_SLOT, 0);
    emit(fd, EV_ABS, ABS_MT_TRACKING_ID, 1);
    emit(fd, EV_ABS, ABS_MT_POSITION_X, tap_x);
    emit(fd, EV_ABS, ABS_MT_POSITION_Y, tap_y);
    emit(fd, EV_KEY, BTN_TOUCH, 1);
    emit(fd, EV_SYN, SYN_REPORT, 0);
    sleep(1);
    emit(fd, EV_ABS, ABS_MT_POSITION_X, tap_x + 20);
    emit(fd, EV_ABS, ABS_MT_POSITION_Y, tap_y + 20);
    emit(fd, EV_SYN, SYN_REPORT, 0);
    sleep(5);
    emit(fd, EV_KEY, BTN_TOUCH, 0);
    emit(fd, EV_ABS, ABS_MT_TRACKING_ID, -1);
    emit(fd, EV_SYN, SYN_REPORT, 0);
    sleep(1);
    ioctl(fd, UI_DEV_DESTROY);
    close(fd);
    return 0;
}
