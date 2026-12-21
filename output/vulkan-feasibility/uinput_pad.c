/* A virtual gamepad for the input test: creates a uinput device named
 * "azahar-test-pad", prints its /dev/input/eventN, and presses A every second.
 *
 *   ./uinput_pad <seconds>
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <linux/uinput.h>

static void emit(int fd, int type, int code, int value) {
    struct input_event ev = { .type = type, .code = code, .value = value };
    write(fd, &ev, sizeof(ev));
}

int main(int argc, char **argv) {
    int seconds = argc > 1 ? atoi(argv[1]) : 15;
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) { perror("open /dev/uinput"); return 1; }
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    const int keys[] = { BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_TL, BTN_TR,
                         BTN_SELECT, BTN_START, BTN_MODE, BTN_DPAD_UP, BTN_DPAD_DOWN,
                         BTN_DPAD_LEFT, BTN_DPAD_RIGHT };
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        ioctl(fd, UI_SET_KEYBIT, keys[i]);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_ABSBIT, ABS_X);
    ioctl(fd, UI_SET_ABSBIT, ABS_Y);
    ioctl(fd, UI_SET_ABSBIT, ABS_RX);
    ioctl(fd, UI_SET_ABSBIT, ABS_RY);
    ioctl(fd, UI_SET_ABSBIT, ABS_HAT0X);
    ioctl(fd, UI_SET_ABSBIT, ABS_HAT0Y);

    struct uinput_user_dev dev;
    memset(&dev, 0, sizeof(dev));
    snprintf(dev.name, sizeof(dev.name), "azahar-test-pad");
    dev.id.bustype = BUS_USB;
    dev.id.vendor = 0x1234;
    dev.id.product = 0x5678;
    dev.id.version = 1;
    /* the RG DS's stick range, so the app's scaling is exercised too */
    for (int a = ABS_X; a <= ABS_Y; a++) { dev.absmin[a] = -1800; dev.absmax[a] = 1800; }
    dev.absmin[ABS_RX] = dev.absmin[ABS_RY] = -1800;
    dev.absmax[ABS_RX] = dev.absmax[ABS_RY] = 1800;
    dev.absmin[ABS_HAT0X] = -1; dev.absmax[ABS_HAT0X] = 1;
    dev.absmin[ABS_HAT0Y] = -1; dev.absmax[ABS_HAT0Y] = 1;
    if (write(fd, &dev, sizeof(dev)) != sizeof(dev)) { perror("write uinput_user_dev"); return 1; }
    if (ioctl(fd, UI_DEV_CREATE) != 0) { perror("UI_DEV_CREATE"); return 1; }

    /* find the event node by name */
    char node[256] = "";
    for (int tries = 0; tries < 50 && !node[0]; tries++) {
        usleep(50000);
        DIR *d = opendir("/sys/class/input");
        struct dirent *e;
        while (d && (e = readdir(d))) {
            if (strncmp(e->d_name, "event", 5)) continue;
            char path[256], name[128] = "";
            snprintf(path, sizeof(path), "/sys/class/input/%s/device/name", e->d_name);
            FILE *f = fopen(path, "r");
            if (!f) continue;
            if (fgets(name, sizeof(name), f) && !strncmp(name, "azahar-test-pad", 15))
                snprintf(node, sizeof(node), "/dev/input/%s", e->d_name);
            fclose(f);
            if (node[0]) break;
        }
        if (d) closedir(d);
    }
    if (!node[0]) { fprintf(stderr, "event node not found\n"); return 1; }
    printf("%s\n", node);
    fflush(stdout);

    const int down_first = argc > 2 && !strcmp(argv[2], "down");
    const int menu_quit = argc > 2 && !strcmp(argv[2], "menu");
    const int stick = argc > 2 && !strcmp(argv[2], "stick");
    const int start_game = argc > 2 && !strcmp(argv[2], "start");
    const int settings_mode = argc > 2 && !strcmp(argv[2], "settings");
    const int picker_mode = argc > 2 && !strcmp(argv[2], "picker");
    const int swap_mode = argc > 2 && !strcmp(argv[2], "swap");
    const int quick_mode = argc > 2 && !strcmp(argv[2], "quick");
    const int quickopen_mode = argc > 2 && !strcmp(argv[2], "quickopen");
    const int quicksave_mode = argc > 2 && !strcmp(argv[2], "quicksave8");
    const int gravity_mode = argc > 2 && !strcmp(argv[2], "gravity");
    const int motiontest_mode = argc > 2 && !strcmp(argv[2], "motiontest");
    int quickopen_open = 0;
    int quicksave_open = 0;
    const int menu2_mode = argc > 2 && !strcmp(argv[2], "menu2");
    const int menu3_mode = argc > 2 && !strcmp(argv[2], "menu3");
    const int menu4_mode = argc > 2 && !strcmp(argv[2], "menu4");
    const int menu5_mode = argc > 2 && !strcmp(argv[2], "menu5");
    const int xenoload_mode = argc > 2 && !strcmp(argv[2], "xenoload");
    const int load3_mode = argc > 2 && !strcmp(argv[2], "load3");
    const int none_mode = argc > 2 && !strcmp(argv[2], "none");
    const int advance_mode = argc > 2 && !strcmp(argv[2], "advance");
    const int back_mode = argc > 2 && !strcmp(argv[2], "back");
    const int both_mode = argc > 2 && !strcmp(argv[2], "both");
    const int starta_mode = argc > 2 && !strcmp(argv[2], "starta");
    for (int t = 0; t < seconds; t++) {
        usleep(1500000);
        if (none_mode) {
            continue;
        }
        if (advance_mode) {
            /* Dismiss the first-run tutorial prompt, then leave the pad alone. */
            if (t == 5 || t == 8 || t == 11) {
                emit(fd, EV_KEY, BTN_EAST, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_EAST, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (back_mode) {
            /* B leaves the help/tutorial page. */
            if (t == 4 || t == 7 || t == 10) {
                emit(fd, EV_KEY, BTN_SOUTH, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_SOUTH, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (both_mode) {
            /* Try A and B alternately while an overlay may be up. */
            const int key = (t & 1) ? BTN_EAST : BTN_SOUTH;
            emit(fd, EV_KEY, key, 1);
            emit(fd, EV_SYN, SYN_REPORT, 0);
            usleep(120000);
            emit(fd, EV_KEY, key, 0);
            emit(fd, EV_SYN, SYN_REPORT, 0);
            continue;
        }
        if (starta_mode) {
            /* Start once, with no input before it, then A repeatedly. */
            if (t < 2) {
                continue;
            }
            const int key = t == 2 ? BTN_START : BTN_EAST;
            emit(fd, EV_KEY, key, 1);
            emit(fd, EV_SYN, SYN_REPORT, 0);
            usleep(120000);
            emit(fd, EV_KEY, key, 0);
            emit(fd, EV_SYN, SYN_REPORT, 0);
            continue;
        }
        if (xenoload_mode) {
            /* Let the title screen settle, open the quick menu, go to Load,
             * open slot 1.  Used to compare cores on the same saved scene. */
            const int press = t == 15 ? BTN_MODE : (t == 18 || t == 21) ? BTN_DPAD_RIGHT :
                              t == 24 ? BTN_EAST : t == 27 ? BTN_EAST : 0;
            if (press) {
                emit(fd, EV_KEY, press, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, press, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (load3_mode) {
            /* Same as xenoload, but pick the third slot.  The quick menu now
             * closes itself when the load succeeds, so no B presses follow. */
            const int press = t == 15 ? BTN_MODE : (t == 18 || t == 21) ? BTN_DPAD_RIGHT :
                              t == 24 ? BTN_EAST : (t == 27 || t == 28) ? BTN_DPAD_RIGHT :
                              t == 30 ? BTN_EAST : 0;
            if (press) {
                emit(fd, EV_KEY, press, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, press, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (menu5_mode) {
            const int press = t == 3 ? BTN_MODE : t == 5 ? BTN_DPAD_DOWN : t == 6 ? BTN_EAST :
                              t == 8 ? BTN_DPAD_DOWN : t == 9 ? BTN_DPAD_DOWN : t == 10 ? BTN_EAST :
                              t == 12 ? BTN_SOUTH : t == 14 ? BTN_SOUTH : t == 16 ? BTN_SOUTH : 0;
            if (press) {
                emit(fd, EV_KEY, press, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, press, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (menu4_mode) {
            const int press = t == 3 ? BTN_MODE : t == 5 ? BTN_DPAD_DOWN : t == 6 ? BTN_EAST :
                              t == 9 ? BTN_SOUTH : t == 11 ? BTN_SOUTH : 0;
            if (press) {
                emit(fd, EV_KEY, press, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, press, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (menu3_mode) {
            const int press = t == 3 ? BTN_TR : t == 5 ? BTN_DPAD_DOWN : t == 6 ? BTN_EAST :
                              t == 86 ? 0 : t == 9 ? BTN_SOUTH : t == 11 ? BTN_SOUTH : 0;
            if (press) {
                emit(fd, EV_KEY, press, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, press, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (menu2_mode) {
            const int press = t == 3 ? BTN_TR : t == 5 ? BTN_DPAD_RIGHT : t == 6 ? BTN_EAST :
                              t == 8 ? BTN_EAST : t == 10 ? BTN_SOUTH : t == 12 ? BTN_DPAD_LEFT :
                              t == 13 ? BTN_DPAD_DOWN : t == 14 ? BTN_EAST : t == 16 ? BTN_SOUTH :
                              t == 18 ? BTN_SOUTH : 0;
            if (press) {
                emit(fd, EV_KEY, press, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, press, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (motiontest_mode) {
            /* Open the live motion-test page, let it run, then close the page,
             * settings, quick-settings and quick-menu with B. */
            int key = 0;
            switch (t) {
            case 10: key = BTN_MODE; break;
            case 11: key = BTN_DPAD_DOWN; break;
            case 12: key = BTN_EAST; break;
            case 13: key = BTN_DPAD_DOWN; break;
            case 14: key = BTN_DPAD_DOWN; break;
            case 15: key = BTN_EAST; break;
            case 16:
                for (int i = 0; i < 13; i++) {
                    emit(fd, EV_KEY, BTN_DPAD_DOWN, 1);
                    emit(fd, EV_SYN, SYN_REPORT, 0);
                    usleep(120000);
                    emit(fd, EV_KEY, BTN_DPAD_DOWN, 0);
                    emit(fd, EV_SYN, SYN_REPORT, 0);
                    usleep(100000);
                }
                break;
            case 17: key = BTN_EAST; break;
            case 26: key = BTN_SOUTH; break;  /* motion test -> settings */
            case 27: key = BTN_SOUTH; break;  /* settings -> quick settings */
            case 28: key = BTN_SOUTH; break;  /* quick settings -> main */
            case 29: key = BTN_SOUTH; break;  /* close quick menu */
            default: break;
            }
            if (key) {
                emit(fd, EV_KEY, key, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, key, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (gravity_mode) {
            /* Quick settings -> Game settings -> gravity calibration row.
             * The helper is started before the app; t=10 (15 s) leaves time for
             * game load and the auto-loaded state. */
            int key = 0;
            switch (t) {
            case 10: key = BTN_MODE; break;
            case 11: key = BTN_DPAD_DOWN; break;   /* Resume -> Quick settings */
            case 12: key = BTN_EAST; break;        /* open Quick settings */
            case 13: key = BTN_DPAD_DOWN; break;   /* volume -> brightness */
            case 14: key = BTN_DPAD_DOWN; break;   /* -> Game settings */
            case 15: key = BTN_EAST; break;        /* open settings */
            case 16:
                for (int i = 0; i < 13; i++) {
                    emit(fd, EV_KEY, BTN_DPAD_DOWN, 1);
                    emit(fd, EV_SYN, SYN_REPORT, 0);
                    usleep(120000);
                    emit(fd, EV_KEY, BTN_DPAD_DOWN, 0);
                    emit(fd, EV_SYN, SYN_REPORT, 0);
                    usleep(100000);
                }
                break;
            case 17: key = BTN_EAST; break;        /* start calibration */
            case 26: key = BTN_SOUTH; break;       /* leave settings */
            case 27: key = BTN_SOUTH; break;       /* quick settings -> main */
            case 28: key = BTN_SOUTH; break;       /* close the quick menu */
            default: break;
            }
            if (key) {
                emit(fd, EV_KEY, key, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, key, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (quicksave_mode) {
            /* Open the quick menu, save the current game to slot 8, then close.
             * Intended for checking the quick-menu save path and the present/KMS
             * serialisation; the caller should use a disposable slot. */
            int key = 0;
            switch (t) {
            case 12: key = BTN_MODE; quicksave_open = 1; break;
            case 14: key = BTN_DPAD_RIGHT; break;     /* main -> Save */
            case 15: key = BTN_EAST; break;           /* open the save page */
            case 17: key = BTN_DPAD_DOWN; break;      /* slot 1 -> 5 */
            case 19: case 20: case 21: key = BTN_DPAD_RIGHT; break; /* -> slot 8 */
            case 23: key = BTN_EAST; break;           /* save */
            case 26: key = BTN_SOUTH; break;          /* page -> main */
            case 28: key = BTN_SOUTH; quicksave_open = 0; break; /* close */
            default: break;
            }
            if (key) {
                emit(fd, EV_KEY, key, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, key, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (quickopen_mode) {
            /* Open the quick menu while the game is presenting, hold it for a
             * few seconds, close it, then repeat.  No save/load is performed. */
            const int phase = t % 9;
            const int key = phase == 3 ? BTN_MODE : phase == 6 ? BTN_SOUTH : 0;
            if (key) {
                if (key == BTN_MODE) quickopen_open = 1;
                else quickopen_open = 0;
                emit(fd, EV_KEY, key, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, key, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (quick_mode) {
            if (t == 3) {                       /* R opens the quick menu */
                emit(fd, EV_KEY, BTN_TR, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_TR, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 5 || t == 10 || t == 14) {   /* DOWN */
                emit(fd, EV_KEY, BTN_DPAD_DOWN, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_DPAD_DOWN, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 6) {                /* A: save */
                emit(fd, EV_KEY, BTN_EAST, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_EAST, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 11) {               /* A: load */
                emit(fd, EV_KEY, BTN_EAST, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_EAST, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 15) {               /* A: settings */
                emit(fd, EV_KEY, BTN_EAST, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_EAST, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 18) {               /* B: back from settings */
                emit(fd, EV_KEY, BTN_SOUTH, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_SOUTH, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 21) {               /* B: resume */
                emit(fd, EV_KEY, BTN_SOUTH, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_SOUTH, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (swap_mode) {
            if (t == 2) {                       /* Select+Start opens the menu */
                emit(fd, EV_KEY, BTN_SELECT, 1);
                emit(fd, EV_KEY, BTN_START, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(200000);
                emit(fd, EV_KEY, BTN_SELECT, 0);
                emit(fd, EV_KEY, BTN_START, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 3) {                /* down to "Swap panels" */
                for (int i = 0; i < 11; i++) {
                    emit(fd, EV_KEY, BTN_DPAD_DOWN, 1);
                    emit(fd, EV_SYN, SYN_REPORT, 0);
                    usleep(120000);
                    emit(fd, EV_KEY, BTN_DPAD_DOWN, 0);
                    emit(fd, EV_SYN, SYN_REPORT, 0);
                    usleep(120000);
                }
            } else if (t == 4) {                /* RIGHT: on */
                emit(fd, EV_KEY, BTN_DPAD_RIGHT, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_DPAD_RIGHT, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 5) {                /* B closes */
                emit(fd, EV_KEY, BTN_SOUTH, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_SOUTH, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (settings_mode) {
            if (t == 2) {                       /* Select+Start opens the menu */
                emit(fd, EV_KEY, BTN_SELECT, 1);
                emit(fd, EV_KEY, BTN_START, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(200000);
                emit(fd, EV_KEY, BTN_SELECT, 0);
                emit(fd, EV_KEY, BTN_START, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 4) {                /* DOWN */
                emit(fd, EV_KEY, BTN_DPAD_DOWN, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_DPAD_DOWN, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 5) {                /* RIGHT */
                emit(fd, EV_KEY, BTN_DPAD_RIGHT, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_DPAD_RIGHT, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 7) {                /* B closes */
                emit(fd, EV_KEY, BTN_SOUTH, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_SOUTH, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (picker_mode) {
            if (t == 1) {                       /* Start opens the settings */
                emit(fd, EV_KEY, BTN_START, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_START, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 3) {                /* DOWN */
                emit(fd, EV_KEY, BTN_DPAD_DOWN, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_DPAD_DOWN, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 4) {                /* RIGHT: change a value */
                emit(fd, EV_KEY, BTN_DPAD_RIGHT, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_DPAD_RIGHT, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 6) {                /* B closes */
                emit(fd, EV_KEY, BTN_SOUTH, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_SOUTH, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            } else if (t == 8) {                /* A starts the first game */
                emit(fd, EV_KEY, BTN_EAST, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_EAST, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (start_game) {
            if (t == 0 || t == 1) {
                emit(fd, EV_KEY, BTN_EAST, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(120000);
                emit(fd, EV_KEY, BTN_EAST, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (stick) {
            switch (t) {
            case 0: emit(fd, EV_ABS, ABS_X, 1800); break;      /* right */
            case 1: emit(fd, EV_ABS, ABS_X, 0); break;
            case 2: emit(fd, EV_ABS, ABS_Y, 1800); break;      /* down */
            case 3: emit(fd, EV_ABS, ABS_Y, 0); break;
            case 4: emit(fd, EV_ABS, ABS_RX, -1800); break;    /* right stick left */
            case 5: emit(fd, EV_ABS, ABS_RX, 0); break;
            }
            emit(fd, EV_SYN, SYN_REPORT, 0);
            continue;
        }
        if (menu_quit) {
            if (t == 9) {   /* the Menu button, 13.5 s in */
                emit(fd, EV_KEY, BTN_MODE, 1);
                emit(fd, EV_SYN, SYN_REPORT, 0);
                usleep(150000);
                emit(fd, EV_KEY, BTN_MODE, 0);
                emit(fd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        if (down_first && t == 0) {
            emit(fd, EV_KEY, BTN_DPAD_DOWN, 1);
            emit(fd, EV_SYN, SYN_REPORT, 0);
            usleep(120000);
            emit(fd, EV_KEY, BTN_DPAD_DOWN, 0);
            emit(fd, EV_SYN, SYN_REPORT, 0);
            usleep(1200000);
        }
        emit(fd, EV_KEY, BTN_EAST, 1);
        emit(fd, EV_SYN, SYN_REPORT, 0);
        usleep(120000);
        emit(fd, EV_KEY, BTN_EAST, 0);
        emit(fd, EV_SYN, SYN_REPORT, 0);
    }
    if ((quickopen_mode && quickopen_open) || (quicksave_mode && quicksave_open)) {
        /* Do not leave the quick menu covering the game when the test ends. */
        emit(fd, EV_KEY, BTN_SOUTH, 1);
        emit(fd, EV_SYN, SYN_REPORT, 0);
        usleep(120000);
        emit(fd, EV_KEY, BTN_SOUTH, 0);
        emit(fd, EV_SYN, SYN_REPORT, 0);
    }
    ioctl(fd, UI_DEV_DESTROY);
    close(fd);
    return 0;
}
