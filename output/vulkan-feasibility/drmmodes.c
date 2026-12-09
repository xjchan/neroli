/* Print the connector modes and their refresh rates. */
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

int main(void) {
    int fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror("card0"); return 1; }
    drmModeRes *res = drmModeGetResources(fd);
    for (int i = 0; res && i < res->count_connectors; i++) {
        drmModeConnector *c = drmModeGetConnector(fd, res->connectors[i]);
        if (!c) continue;
        printf("connector %u type %u id %u connected=%d modes=%d\n", c->connector_id,
               c->connector_type, c->connector_type_id, c->connection, c->count_modes);
        for (int m = 0; m < c->count_modes && m < 6; m++)
            printf("  %s %ux%u %uHz clock=%u\n", c->modes[m].name, c->modes[m].hdisplay,
                   c->modes[m].vdisplay, c->modes[m].vrefresh, c->modes[m].clock);
        drmModeFreeConnector(c);
    }
    if (res) drmModeFreeResources(res);
    close(fd);
    return 0;
}
