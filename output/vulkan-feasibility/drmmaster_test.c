#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

int main(void) {
    int fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror("open"); return 1; }
    drmVersionPtr v = drmGetVersion(fd);
    printf("driver: %s %d.%d.%d\n", v ? v->name : "?", v ? v->version_major : 0,
           v ? v->version_minor : 0, v ? v->version_patchlevel : 0);
    if (v) drmFreeVersion(v);
    errno = 0;
    int r = drmSetMaster(fd);
    printf("drmSetMaster: %d errno=%d (%s)\n", r, errno, strerror(errno));
    if (r == 0) {
        drm_magic_t magic = 0;
        if (drmGetMagic(fd, &magic) == 0) printf("magic=%u\n", magic);
        drmDropMaster(fd);
        printf("dropped\n");
    }
    close(fd);
    return 0;
}
