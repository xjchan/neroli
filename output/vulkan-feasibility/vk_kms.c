#define _GNU_SOURCE
#include "libretro.h"
#include "libretro_vulkan.h"
#include "font8x8.h"
#include "ui_font.h"
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <signal.h>
#include <execinfo.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <pthread.h>
#include <sched.h>
#include <dirent.h>
#include <sys/syscall.h>
#include <strings.h>
#include <alsa/asoundlib.h>
#include <math.h>
#include <libdrm/drm.h>
#include <libdrm/drm_fourcc.h>
#include <libdrm/drm_mode.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>

static struct retro_hw_render_callback g_hw;
static const struct retro_hw_render_context_negotiation_interface_vulkan *g_neg;
static struct retro_hw_render_interface_vulkan g_iface;
static VkInstance g_instance;
static VkPhysicalDevice g_phys;
static struct retro_vulkan_context g_ctx;
static int g_frames;
static uint64_t g_app_start;
static int g_vulkan;

/* run.py sets NEROLI_CORE explicitly.  A direct frontend run uses the core
 * next to this executable, which is where the runtime keeps it too. */
static const char *bundled_core_path(void) {
    static char path[512];
    char exe[512];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n <= 0) return NULL;
    exe[n] = '\0';
    char *slash = strrchr(exe, '/');
    if (!slash) return NULL;
    *slash = '\0';
    snprintf(path, sizeof path, "%s/neroli_vk.so", exe);
    return access(path, R_OK) == 0 ? path : NULL;
}

static void log_cb(enum retro_log_level level, const char *fmt, ...) {
    /* The core logs every HLE call at Debug: a few hundred KB a second written
     * to the card.  Keep Info and above for the app, Debug only for debugging. */
    if (level == RETRO_LOG_DEBUG && !getenv("NEROLI_DEBUG_LOG")) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "[%d] ", level);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

static bool has_instance_ext(const char *name) {
    uint32_t n = 0;
    vkEnumerateInstanceExtensionProperties(NULL, &n, NULL);
    VkExtensionProperties *e = calloc(n, sizeof(*e));
    vkEnumerateInstanceExtensionProperties(NULL, &n, e);
    bool found = false;
    for (uint32_t i = 0; i < n; i++) if (!strcmp(e[i].extensionName, name)) found = true;
    free(e);
    return found;
}


static VkDebugUtilsMessengerEXT g_messenger;

static VKAPI_ATTR VkBool32 VKAPI_CALL dbg_cb(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT types,
    const VkDebugUtilsMessengerCallbackDataEXT *data, void *user) {
    (void)severity; (void)user;
    if (types & VK_DEBUG_UTILS_MESSAGE_TYPE_DEVICE_ADDRESS_BINDING_BIT_EXT) {
        const VkDeviceAddressBindingCallbackDataEXT *b =
            (const VkDeviceAddressBindingCallbackDataEXT *)data->pNext;
        if (b && b->baseAddress <= 0xA002000ull &&
            b->baseAddress + b->size >= 0xA000000ull) {
            const char *name = (data->objectCount && data->pObjects &&
                                data->pObjects[0].pObjectName)
                                   ? data->pObjects[0].pObjectName : "";
            VkObjectType otype = (data->objectCount && data->pObjects)
                                   ? data->pObjects[0].objectType : 0;
            fprintf(stderr, "%s base=%llx size=%llu type=%d flags=%x objtype=%u count=%u name=%s\n",
                    b->bindingType == VK_DEVICE_ADDRESS_BINDING_TYPE_BIND_EXT ? "BIND" : "UNBIND",
                    (unsigned long long)b->baseAddress,
                    (unsigned long long)b->size, b->bindingType, b->flags,
                    otype, data->objectCount, name);
        }
    }
    return VK_FALSE;
}

static bool create_instance(const VkApplicationInfo *app) {
    const char *exts[4];
    uint32_t ne = 0;
    if (has_instance_ext(VK_KHR_SURFACE_EXTENSION_NAME)) exts[ne++] = VK_KHR_SURFACE_EXTENSION_NAME;
    if (has_instance_ext(VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME)) exts[ne++] = VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME;
    if (has_instance_ext(VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) exts[ne++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    VkApplicationInfo fallback = {0};
    if (!app) {
        fallback.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        fallback.pApplicationName = "vktest";
        fallback.apiVersion = VK_API_VERSION_1_1;
        app = &fallback;
    }
    VkInstanceCreateInfo ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = app;
    ci.enabledExtensionCount = ne;
    ci.ppEnabledExtensionNames = exts;
    VkResult r = vkCreateInstance(&ci, NULL, &g_instance);
    fprintf(stderr, "vkCreateInstance: %d (api %u.%u.%u, exts %u)\n", r,
            VK_API_VERSION_MAJOR(app->apiVersion), VK_API_VERSION_MINOR(app->apiVersion),
            VK_API_VERSION_PATCH(app->apiVersion), ne);
    if (r) return false;
    {
        PFN_vkCreateDebugUtilsMessengerEXT create_dbg =
            (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
                g_instance, "vkCreateDebugUtilsMessengerEXT");
        VkDebugUtilsMessengerCreateInfoEXT ci = {0};
        ci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
        ci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
        ci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                         VK_DEBUG_UTILS_MESSAGE_TYPE_DEVICE_ADDRESS_BINDING_BIT_EXT;
        ci.pfnUserCallback = dbg_cb;
        if (create_dbg) create_dbg(g_instance, &ci, NULL, &g_messenger);
    }
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(g_instance, &n, NULL);
    if (!n) { fprintf(stderr, "no Vulkan device\n"); return false; }
    VkPhysicalDevice *d = calloc(n, sizeof(*d));
    vkEnumeratePhysicalDevices(g_instance, &n, d);
    g_phys = d[0];
    free(d);
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(g_phys, &p);
    fprintf(stderr, "Vulkan: %s api %u.%u.%u\n", p.deviceName,
            VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion),
            VK_API_VERSION_PATCH(p.apiVersion));
    return true;
}


/* ---- minimal DRM/KMS presenter for the native Vulkan path ------------------ */
/*
 * libmali cannot export a dma-buf: vkGetPhysicalDeviceImageFormatProperties2()
 * reports no external-memory support and vkGetMemoryFdKHR() returns no fd.  It
 * can *import* one, though: a DRM dumb buffer imported with
 * VK_EXT_external_memory_dma_buf is rendered into by the GPU and scanned out by
 * the display controller (artifacts/vkimport-mali.txt).  The presenter keeps
 * two imported dumb buffers per panel, blits the core's frame into the next one
 * and page-flips to it, with no CPU copy.
 *
 * The dumb buffers are registered as DRM_FORMAT_ABGR8888 (memory R,G,B,A), the
 * byte order of the core's R8G8B8A8 output image.
 */

struct kms_out {
    uint32_t connector;
    uint32_t crtc;
    uint32_t type_id;
    drmModeModeInfo mode;
};

struct kms_buf {
    void *px;   /* the dumb buffer, mapped for the FPS overlay and dumps */
    uint32_t handle;
    uint32_t fb;
    uint32_t pitch;
    uint64_t size;
    VkImage img;
    VkDeviceMemory mem;
    VkImageLayout layout;
};

struct kms_panel {
    struct kms_out out;
    struct kms_buf buf[3];
    int index;
};

static int kms_fd = -1;
static struct kms_out kms_out[2];
static struct kms_panel kms_panel[2];
static int kms_count;
static int kms_inited;
static uint32_t kms_w, kms_h;
static VkCommandPool kms_pool;
static VkCommandBuffer kms_cmd;
static int kms_flip_seen;
static int kms_flip_submitted;
/* Triple buffering: the image flipped now was blitted last frame; today's blit
 * is flipped next frame.  The GPU work is a frame ahead of the display, so the
 * queue wait leaves the per-frame path. */
static int kms_front = -1;   /* displayed (the last flip's target) */
static int kms_ready = -1;   /* blitted, to flip at the next present */
static int kms_spare = 0;    /* free to blit into now */
static VkFence kms_fence[3];
static int kms_busy_count;
static int kms_timeout_count;
static drmEventContext kms_ev;
static uint32_t g_src_w = 400, g_src_h = 480;
static VkImage kms_src_img;
static VkImageLayout kms_src_layout = VK_IMAGE_LAYOUT_UNDEFINED;
static VkFormat kms_src_format;
static VkPhysicalDeviceMemoryProperties kms_mem_props;
static double g_kms_ms;
static double g_kms_wait_ms, g_kms_blit_ms;

/* Set by the Menu button, Select+Start, or SIGTERM: the frame loop ends and the
 * normal teardown runs, so the launcher can hand the GPU back to Panfrost. */
static volatile sig_atomic_t g_quit;

/* The core's GPU worker thread submits to the same queue (the frontend's
 * lock_queue/unlock_queue are the interface's serialisation points), so our
 * presentation submits take the same lock. */
static pthread_mutex_t g_queue_lock = PTHREAD_MUTEX_INITIALIZER;

/* With the GPU decoder thread the core presents the last frame while the main
 * thread may already be opening the quick menu.  The KMS page-flip/event state
 * is shared and not safe to use from both threads.  The menu therefore pauses
 * the core's presents while it owns the display; this waits for an already
 * running present before the menu's first flip. */
static pthread_mutex_t g_present_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_present_paused;

static void pause_game_presents(void) {
    pthread_mutex_lock(&g_present_lock);
    g_present_paused = 1;
    pthread_mutex_unlock(&g_present_lock);
}

static void resume_game_presents(void) {
    pthread_mutex_lock(&g_present_lock);
    g_present_paused = 0;
    pthread_mutex_unlock(&g_present_lock);
}

/* app_* settings are the frontend's own; defined with the settings table. */
static int app_flag(const char *key);

static void kms_flip_handler(int fd, unsigned seq, unsigned sec, unsigned usec, void *data) {
    (void)fd; (void)seq; (void)sec; (void)usec;
    (*(int *)data)++;
}

static int kms_pick_memory(VkMemoryRequirements req, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < kms_mem_props.memoryTypeCount; i++)
        if ((req.memoryTypeBits & (1u << i)) &&
            (kms_mem_props.memoryTypes[i].propertyFlags & want) == want)
            return (int)i;
    for (uint32_t i = 0; i < kms_mem_props.memoryTypeCount; i++)
        if (req.memoryTypeBits & (1u << i)) return (int)i;
    return -1;
}

/* Create a dumb buffer, register it for scanout and import it as a Vulkan
 * image.  The import consumes the dma-buf fd. */
static int kms_make_buf(struct kms_buf *b, int panel) {
    struct drm_mode_create_dumb create = { .height = kms_h, .width = kms_w, .bpp = 32 };
    if (drmIoctl(kms_fd, DRM_IOCTL_MODE_CREATE_DUMB, &create) != 0) {
        fprintf(stderr, "KMS: panel %d dumb create: %s\n", panel, strerror(errno));
        return 0;
    }
    b->handle = create.handle;
    b->pitch = create.pitch;
    b->size = create.size;

    /* ABGR8888: memory is R,G,B,A, which is what the core's image holds. */
    const uint32_t handles[4] = { b->handle, 0, 0, 0 };
    const uint32_t pitches[4] = { b->pitch, 0, 0, 0 };
    const uint32_t offsets[4] = { 0, 0, 0, 0 };
    if (drmModeAddFB2(kms_fd, kms_w, kms_h, DRM_FORMAT_ABGR8888, handles, pitches,
                      offsets, &b->fb, 0) != 0) {
        fprintf(stderr, "KMS: panel %d AddFB2: %s\n", panel, strerror(errno));
        return 0;
    }

    /* The letterbox bars stay black: fill the buffer once before importing.
     * The mapping is kept: the FPS overlay and the dumps read/write it. */
    struct drm_mode_map_dumb map = { .handle = b->handle };
    if (drmIoctl(kms_fd, DRM_IOCTL_MODE_MAP_DUMB, &map) == 0) {
        void *p = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, kms_fd, map.offset);
        if (p != MAP_FAILED) { memset(p, 0, b->size); b->px = p; }
    }

    int fd = -1;
    if (drmPrimeHandleToFD(kms_fd, b->handle, DRM_CLOEXEC, &fd) != 0 || fd < 0) {
        fprintf(stderr, "KMS: panel %d drmPrimeHandleToFD: %s\n", panel, strerror(errno));
        return 0;
    }

    const VkExternalMemoryImageCreateInfo ext = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
    };
    const VkImageCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = &ext,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = { kms_w, kms_h, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_LINEAR,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VkResult r = vkCreateImage(g_ctx.device, &ici, NULL, &b->img);
    if (r != VK_SUCCESS) {
        fprintf(stderr, "KMS: panel %d vkCreateImage(import): %d\n", panel, r);
        close(fd);
        return 0;
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g_ctx.device, b->img, &req);
    const VkMemoryDedicatedAllocateInfo ded = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
        .image = b->img,
    };
    const VkImportMemoryFdInfoKHR imp = {
        .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,
        .pNext = &ded,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
        .fd = fd,
    };
    const VkMemoryAllocateInfo ai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = &imp,
        .allocationSize = req.size,
        .memoryTypeIndex = (uint32_t)kms_pick_memory(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT),
    };
    r = vkAllocateMemory(g_ctx.device, &ai, NULL, &b->mem);
    if (r != VK_SUCCESS) {
        fprintf(stderr, "KMS: panel %d vkAllocateMemory(import): %d\n", panel, r);
        close(fd);
        return 0;
    }
    if (vkBindImageMemory(g_ctx.device, b->img, b->mem, 0) != VK_SUCCESS) return 0;
    b->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return 1;
}

static int kms_panel_init(struct kms_panel *p, int i) {
    p->out = kms_out[i];
    p->index = i;
    for (int b = 0; b < 3; b++)
        if (!kms_make_buf(&p->buf[b], i)) return 0;
    fprintf(stderr, "KMS: panel %d buffer %ux%u pitch %u\n", i, kms_w, kms_h, p->buf[0].pitch);
    return 1;
}

/* Take DRM master as early as possible: libmali's Vulkan device creation opens
 * /dev/dri/card0 itself and calls drmSetMaster, so a later attempt from our own
 * fd gets EBUSY.  Called from main() before the core is loaded. */
static int kms_open_master(void) {
    if (kms_fd >= 0) return 1;
    kms_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (kms_fd < 0) { fprintf(stderr, "KMS: open card0: %s\n", strerror(errno)); return 0; }
    /* The menu may still be closing its DRM fd; give it a moment. */
    int master = -1;
    for (int tries = 0; tries < 100; tries++) {
        master = drmSetMaster(kms_fd);
        if (master == 0) break;
        usleep(50000);
    }
    if (master != 0) fprintf(stderr, "KMS: drmSetMaster: %s\n", strerror(errno));
    else fprintf(stderr, "KMS: DRM master\n");
    return master == 0;
}

/* The DSI panels and their CRTCs; the picker and the presenter both need them. */
static int kms_find_outputs(void) {
    if (kms_count) return kms_count;
    drmModeRes *res = drmModeGetResources(kms_fd);
    if (!res) { fprintf(stderr, "KMS: no resources\n"); return 0; }
    kms_count = 0;
    for (int i = 0; i < res->count_connectors && kms_count < 2; i++) {
        drmModeConnector *c = drmModeGetConnector(kms_fd, res->connectors[i]);
        if (!c) continue;
        if (c->connector_type != DRM_MODE_CONNECTOR_DSI ||
            c->connection != DRM_MODE_CONNECTED || c->count_modes == 0) {
            drmModeFreeConnector(c);
            continue;
        }
        drmModeEncoder *e = c->encoder_id ? drmModeGetEncoder(kms_fd, c->encoder_id) : NULL;
        uint32_t crtc = e ? e->crtc_id : 0;
        if (!crtc && res->count_crtcs) crtc = res->crtcs[0];
        if (e) drmModeFreeEncoder(e);
        if (!crtc) { drmModeFreeConnector(c); continue; }
        kms_out[kms_count].connector = c->connector_id;
        kms_out[kms_count].crtc = crtc;
        kms_out[kms_count].type_id = c->connector_type_id;
        kms_out[kms_count].mode = c->modes[0];
        for (int m = 0; m < c->count_modes; m++)
            if (c->modes[m].hdisplay == 640 && c->modes[m].vdisplay == 480)
                kms_out[kms_count].mode = c->modes[m];
        fprintf(stderr, "KMS: connector %u (type %u id %u) crtc %u mode %s %ux%u\n",
                c->connector_id, c->connector_type, c->connector_type_id, crtc,
                kms_out[kms_count].mode.name,
                kms_out[kms_count].mode.hdisplay, kms_out[kms_count].mode.vdisplay);
        kms_count++;
        drmModeFreeConnector(c);
    }
    drmModeFreeResources(res);
    if (!kms_count) { fprintf(stderr, "KMS: no connected DSI panel\n"); return 0; }
    kms_w = kms_out[0].mode.hdisplay;
    kms_h = kms_out[0].mode.vdisplay;
    return kms_count;
}

static int kms_init(void) {
    if (!kms_open_master()) return 0;
    if (!kms_find_outputs()) return 0;

    vkGetPhysicalDeviceMemoryProperties(g_phys, &kms_mem_props);
    VkCommandPoolCreateInfo pci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .queueFamilyIndex = g_ctx.queue_family_index,
    };
    if (vkCreateCommandPool(g_ctx.device, &pci, NULL, &kms_pool) != VK_SUCCESS) return 0;
    VkCommandBufferAllocateInfo cai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = kms_pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    if (vkAllocateCommandBuffers(g_ctx.device, &cai, &kms_cmd) != VK_SUCCESS) return 0;
    for (int i = 0; i < 3; i++) {
        const VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        if (vkCreateFence(g_ctx.device, &fci, NULL, &kms_fence[i]) != VK_SUCCESS) return 0;
    }

    for (int i = 0; i < kms_count; i++)
        if (!kms_panel_init(&kms_panel[i], i)) return 0;

    memset(&kms_ev, 0, sizeof(kms_ev));
    kms_ev.version = DRM_EVENT_CONTEXT_VERSION;
    kms_ev.page_flip_handler = kms_flip_handler;
    kms_inited = 1;
    fprintf(stderr, "KMS: ready, %d panel(s), triple-buffered pipelined page flip\n", kms_count);
    return 1;
}

static void kms_setcrtc(int index) {
    for (int i = 0; i < kms_count; i++) {
        struct kms_panel *p = &kms_panel[i];
        if (drmModeSetCrtc(kms_fd, p->out.crtc, p->buf[index].fb, 0, 0,
                           &p->out.connector, 1, &p->out.mode) != 0)
            fprintf(stderr, "KMS: SetCrtc %d: %s\n", i, strerror(errno));
    }
}

static void kms_flip(int index) {
    int submitted = 0;
    for (int i = 0; i < kms_count; i++) {
        struct kms_panel *p = &kms_panel[i];
        int r = drmModePageFlip(kms_fd, p->out.crtc, p->buf[index].fb,
                                DRM_MODE_PAGE_FLIP_EVENT, &kms_flip_seen);
        if (r) {
            kms_busy_count++;
            fprintf(stderr, "KMS: page flip %d: %s (modeset fallback)\n", i, strerror(errno));
            drmModeSetCrtc(kms_fd, p->out.crtc, p->buf[index].fb, 0, 0,
                           &p->out.connector, 1, &p->out.mode);
            continue;
        }
        submitted++;
    }
    kms_flip_submitted += submitted;
}

/* The flip submitted last frame: waiting here (after the core has rendered this
 * frame) lets the render overlap the vblank, and the buffers it frees become
 * safe to draw into. */
static void kms_wait_flips(void) {
    while (kms_flip_seen < kms_flip_submitted) {
        struct pollfd pfd = { kms_fd, POLLIN, 0 };
        int pr = poll(&pfd, 1, 20);
        if (pr <= 0) { kms_timeout_count++; break; }
        drmHandleEvent(kms_fd, &kms_ev);
    }
}

/* Debug aid: write the two panels' buffers of one frame to <prefix>-panelN.raw. */
static void kms_dump(const char *prefix, int index) {
    if (index < 0) return;
    vkWaitForFences(g_ctx.device, 1, &kms_fence[index], VK_TRUE, UINT64_MAX);
    for (int i = 0; i < kms_count; i++) {
        struct kms_buf *b = &kms_panel[i].buf[index];
        if (!b->px) continue;
        char path[256];
        snprintf(path, sizeof(path), "%s-%s.raw", prefix, i == 0 ? "panel0" : "panel1");
        FILE *f = fopen(path, "wb");
        if (f) {
            for (uint32_t y = 0; y < kms_h; y++)
                fwrite((const char *)b->px + (size_t)y * b->pitch, kms_w * 4, 1, f);
            fclose(f);
            fprintf(stderr, "KMS: dumped %s\n", path);
        }
    }
}

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static double thread_cpu_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

/* ---- optional per-frame / per-thread trace (VK_KMS_TRACE=1) ---------------
 * Frame percentiles separate the time spent in retro_run() (CPU side plus the
 * core's GPU waits) from the presenter's vblank wait and blit.  The sampler
 * reads /proc/self/task so a frame that is CPU-bound names the thread that
 * spent it.  Off unless VK_KMS_TRACE is set; no effect on the normal path. */
#define TRACE_CAP 65536
#define TRACE_MAX_TIDS 64
static int g_trace;
static volatile sig_atomic_t g_trace_stop;
static pthread_t g_trace_thread;
static int g_t_n;
static double g_t_interval[TRACE_CAP], g_t_core[TRACE_CAP], g_t_present[TRACE_CAP];
static double g_t_wait[TRACE_CAP], g_t_blit[TRACE_CAP], g_t_cpu[TRACE_CAP], g_t_tcpu[TRACE_CAP];
static double g_t_gap[TRACE_CAP];
static int g_trace_from;
static const char *(*g_hitch_summary)(void);
struct trace_tid {
    pid_t tid;
    char comm[32];
    unsigned long long utime, stime;
    int have;
};
static struct trace_tid g_tids[TRACE_MAX_TIDS];
static int g_tid_count;

static int trace_cmp(const void *a, const void *b) {
    const double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

static void trace_pct(const char *name, double *v, int n) {
    double sum = 0;
    for (int i = 0; i < n; i++) sum += v[i];
    qsort(v, n, sizeof(*v), trace_cmp);
    const int i50 = (int)(0.50 * (n - 1)), i95 = (int)(0.95 * (n - 1)), i99 = (int)(0.99 * (n - 1));
    fprintf(stderr, "TRACE %-9s mean=%.3f p50=%.3f p95=%.3f p99=%.3f max=%.3f ms\n",
            name, sum / n, v[i50], v[i95], v[i99], v[n - 1]);
}

static void trace_add(double interval, double core, double present, double wait, double blit,
                      double cpu, double tcpu, double gap) {
    if (!g_trace || g_t_n >= TRACE_CAP) return;
    const int i = g_t_n++;
    g_t_interval[i] = interval; g_t_core[i] = core; g_t_present[i] = present;
    g_t_wait[i] = wait; g_t_blit[i] = blit; g_t_cpu[i] = cpu; g_t_tcpu[i] = tcpu;
    g_t_gap[i] = gap;
}

static void trace_dump(void) {
    if (!g_trace || g_t_n == 0) return;
    int over167 = 0, over20 = 0, over33 = 0;
    for (int i = 0; i < g_t_n; i++) {
        if (g_t_interval[i] > 16.667) over167++;
        if (g_t_interval[i] > 20.0) over20++;
        if (g_t_interval[i] > 33.0) over33++;
    }
    fprintf(stderr, "TRACE frames=%d over16.7=%d over20=%d over33=%d\n",
            g_t_n, over167, over20, over33);
    trace_pct("interval", g_t_interval, g_t_n);
    trace_pct("retro_run", g_t_core, g_t_n);
    trace_pct("present", g_t_present, g_t_n);
    trace_pct("  wait", g_t_wait, g_t_n);
    trace_pct("  blit", g_t_blit, g_t_n);
    trace_pct("cpu_only", g_t_cpu, g_t_n);
    trace_pct("cpu_thr", g_t_tcpu, g_t_n);
    trace_pct("gap", g_t_gap, g_t_n);
}

/* /proc/self/task/<tid>/stat: comm in parentheses, then fields 3..15. */
static int trace_read_stat(pid_t tid, char *comm, size_t comm_size,
                           unsigned long long *utime, unsigned long long *stime) {
    char path[64], buf[512];
    snprintf(path, sizeof(path), "/proc/self/task/%d/stat", tid);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(buf, sizeof(buf), f)) { fclose(f); return -1; }
    fclose(f);
    char *lp = strchr(buf, '('), *rp = strrchr(buf, ')');
    if (!lp || !rp || rp <= lp) return -1;
    size_t n = (size_t)(rp - lp - 1);
    if (n >= comm_size) n = comm_size - 1;
    memcpy(comm, lp + 1, n);
    comm[n] = '\0';
    char state;
    if (sscanf(rp + 1, " %c %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %llu %llu",
               &state, utime, stime) != 3) return -1;
    return 0;
}

static void trace_sample(void) {
    static double last_ms;
    const double now = now_ms();
    const double dt = last_ms > 0 ? (now - last_ms) / 1000.0 : 0;
    last_ms = now;
    const long hz = sysconf(_SC_CLK_TCK);
    const pid_t self = (pid_t)syscall(SYS_gettid);
    unsigned long long total = 0;
    DIR *d = opendir("/proc/self/task");
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        const pid_t tid = (pid_t)atoi(e->d_name);
        if (tid == self) continue;
        char comm[32];
        unsigned long long ut, st;
        if (trace_read_stat(tid, comm, sizeof(comm), &ut, &st)) continue;
        int slot = -1;
        for (int i = 0; i < g_tid_count; i++)
            if (g_tids[i].tid == tid) { slot = i; break; }
        if (slot < 0) {
            if (g_tid_count >= TRACE_MAX_TIDS) continue;
            slot = g_tid_count++;
            g_tids[slot].tid = tid;
            snprintf(g_tids[slot].comm, sizeof(g_tids[slot].comm), "%s", comm);
            g_tids[slot].have = 1;
            g_tids[slot].utime = ut;
            g_tids[slot].stime = st;
            fprintf(stderr, "TRACE THREAD base tid=%d comm=%s cpu=%.1fms\n", tid, comm,
                    hz > 0 ? (double)(ut + st) * 1000.0 / hz : 0.0);
            continue;
        }
        const double ms = hz > 0 ? (double)((ut - g_tids[slot].utime) + (st - g_tids[slot].stime)) *
                                      1000.0 / hz : 0.0;
        g_tids[slot].utime = ut;
        g_tids[slot].stime = st;
        total += (unsigned long long)(ms > 0 ? ms + 0.5 : 0);
        fprintf(stderr, "TRACE THREAD dt=%.1fs tid=%d comm=%s cpu=%.2fms\n", dt, tid, comm, ms);
    }
    closedir(d);
    if (dt > 0) fprintf(stderr, "TRACE THREADS dt=%.1fs total=%.1fms\n", dt, (double)total);
}

static void *trace_thread_fn(void *arg) {
    (void)arg;
    for (int tick = 0; tick < 36000 && !g_trace_stop; tick++) {
        usleep(100000);
        if (tick % 20 == 19) trace_sample();
    }
    return NULL;
}

static void trace_init(void) {
    const char *env = getenv("VK_KMS_TRACE");
    if (!env || !atoi(env)) return;
    if (getenv("VK_KMS_TRACE_FROM")) g_trace_from = atoi(getenv("VK_KMS_TRACE_FROM"));
    g_trace = 1;
    if (pthread_create(&g_trace_thread, NULL, trace_thread_fn, NULL) != 0) {
        perror("TRACE: pthread_create");
        g_trace = 0;
    }
}

static void trace_finish(void) {
    if (!g_trace) return;
    g_trace_stop = 1;
    pthread_join(g_trace_thread, NULL);
    trace_dump();
    g_trace = 0;
}

static const char *const DIG[10][7] = {
    { ".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###." }, { "..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###." },
    { ".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####" }, { "#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###." },
    { "...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#." }, { "#####", "#....", "####.", "....#", "....#", "#...#", ".###." },
    { "..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###." }, { "#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..." },
    { ".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###." }, { ".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.." } };


static double g_fps, g_fps_t0;
static int g_fps_frames;
static void kms_fps_tick(void) {
    const double t = now_ms();
    if (g_fps_t0 <= 0) g_fps_t0 = t;
    g_fps_frames++;
    const double dt = (t - g_fps_t0) / 1000.0;
    if (dt >= 0.5) {
        g_fps = g_fps_frames / dt;
        g_fps_t0 = t;
        g_fps_frames = 0;
    }
}


static void kms_overlay_fps(int index);

static void kms_show(VkImage src, VkImageLayout src_layout, VkFormat fmt,
                     uint32_t w, uint32_t h) {
    if (!kms_inited) return;
    const double t0 = now_ms();
    if (src != kms_src_img) {
        kms_src_img = src;
        kms_src_layout = src_layout;
        kms_src_format = fmt;
    }

    /* The previous frame's flip must be in before another can be queued, and it
     * frees the buffer drawn into two frames ago. */
    kms_wait_flips();
    const double t1 = now_ms();
    g_kms_wait_ms += t1 - t0;

    const int first = kms_front < 0;
    const int drawing = first ? 0 : kms_spare;
    const int flip_target = first ? -1 : kms_ready;

    /* The target of this frame's flip was blitted a frame ago; normally done. */
    if (flip_target >= 0 &&
        vkGetFenceStatus(g_ctx.device, kms_fence[flip_target]) == VK_NOT_READY)
        vkWaitForFences(g_ctx.device, 1, &kms_fence[flip_target], VK_TRUE, UINT64_MAX);

    VkCommandBufferBeginInfo bi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    vkBeginCommandBuffer(kms_cmd, &bi);

    VkImageMemoryBarrier sb = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_MEMORY_READ_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
        .oldLayout = kms_src_layout,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = src,
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
    };
    vkCmdPipelineBarrier(kms_cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &sb);
    kms_src_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

    for (int i = 0; i < kms_count; i++) {
        struct kms_panel *p = &kms_panel[i];
        struct kms_buf *dst = &p->buf[drawing];
        int sx = 0, sy = 0, sw = (int)w, sh = (int)h;
        /* The core's 400x480 frame holds the top screen 400x240 and the bottom
         * one 320x240 with 40-pixel pillars.  The panels are 640x480, so fit
         * each screen inside its panel without stretching it (or fill it when
         * the settings ask), with the two panels swapped if asked. */
        /* The core's frame is 400x480 at 1x and scales by the resolution
         * factor (1200x1440 at 3x); the two screens sit in it at the same
         * proportions.  Crop each screen by that scale instead of the 1x
         * coordinates, which showed only the top-left corner. */
        const double scale = (w >= 400.0 && h >= 480.0) ? (double)w / 400.0 : 0.0;
        if (scale > 0.0 && fabs((double)h - 480.0 * scale) < 0.5) {
            int top = (p->index == 1);
            if (app_flag("app_swap_screens")) top = !top;
            if (top) { sx = 0; sy = 0; sw = (int)(400 * scale); sh = (int)(240 * scale); }
            else { sx = (int)(40 * scale); sy = (int)(240 * scale); sw = (int)(320 * scale); sh = (int)(240 * scale); }
        }
        int dw = (int)kms_w, dh = (int)kms_h, dx = 0, dy = 0;
        if (!app_flag("app_stretch")) {
            if ((int64_t)kms_w * sh <= (int64_t)kms_h * sw) {
                dw = (int)kms_w; dh = (int)((int64_t)sh * kms_w / sw);
            } else {
                dh = (int)kms_h; dw = (int)((int64_t)sw * kms_h / sh);
            }
            dx = ((int)kms_w - dw) / 2;
            dy = ((int)kms_h - dh) / 2;
        }

        VkImageMemoryBarrier db = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_MEMORY_READ_BIT,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = dst->layout,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = dst->img,
            .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        };
        vkCmdPipelineBarrier(kms_cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &db);
        dst->layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;

        const VkImageBlit region = {
            .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .srcOffsets = { { sx, sy, 0 }, { sx + sw, sy + sh, 1 } },
            .dstOffsets = { { dx, dy, 0 }, { dx + dw, dy + dh, 1 } },
        };
        vkCmdBlitImage(kms_cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       dst->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       1, &region, VK_FILTER_NEAREST);

        /* Make the writes available to the display controller before the flip. */
        VkImageMemoryBarrier fb = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = dst->img,
            .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        };
        vkCmdPipelineBarrier(kms_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &fb);
        dst->layout = VK_IMAGE_LAYOUT_GENERAL;
    }

    /* The core expects its output image back in SHADER_READ_ONLY_OPTIMAL. */
    VkImageMemoryBarrier eb = sb;
    eb.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    eb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    eb.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    eb.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(kms_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &eb);
    kms_src_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    vkEndCommandBuffer(kms_cmd);
    const VkSubmitInfo si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &kms_cmd,
    };
    vkResetFences(g_ctx.device, 1, &kms_fence[drawing]);
    pthread_mutex_lock(&g_queue_lock);
    const VkResult result = vkQueueSubmit(g_ctx.queue, 1, &si, kms_fence[drawing]);
    pthread_mutex_unlock(&g_queue_lock);
    const double t2 = now_ms();
    g_kms_blit_ms += t2 - t1;
    if (result != VK_SUCCESS) fprintf(stderr, "KMS: vkQueueSubmit: %d\n", result);

    if (first) {
        /* The very first frame has nothing to flip to: wait for its blit and
         * show it with a modeset. */
        vkWaitForFences(g_ctx.device, 1, &kms_fence[drawing], VK_TRUE, UINT64_MAX);
        kms_fps_tick();
        kms_overlay_fps(drawing);
        kms_setcrtc(drawing);
        kms_front = drawing;
        kms_ready = -1;
        kms_spare = (drawing + 1) % 3;
    } else if (app_flag("app_low_latency")) {
        /* Low latency: wait for this frame's blit and flip it now, instead of
         * flipping the previous frame.  One frame (~16.7 ms) less display
         * latency; a missed vblank repeats the frame. */
        vkWaitForFences(g_ctx.device, 1, &kms_fence[drawing], VK_TRUE, UINT64_MAX);
        kms_fps_tick();
        kms_overlay_fps(drawing);
        kms_flip(drawing);
        kms_front = drawing;
        kms_ready = -1;
        kms_spare = (drawing + 1) % 3;
    } else {
        kms_fps_tick();
        if (flip_target >= 0) kms_overlay_fps(flip_target);
        if (flip_target >= 0) kms_flip(flip_target);
        const int old_front = kms_front;
        if (flip_target >= 0) {
            kms_front = flip_target;
            kms_ready = drawing;
            kms_spare = old_front;
        } else {
            kms_ready = drawing;
            kms_spare = 3 - kms_front - drawing;
        }
    }

    static int shown;
    shown++;
    const char *dump = getenv("VK_KMS_DUMP");
    int dump_at = getenv("VK_KMS_DUMP_AT") ? atoi(getenv("VK_KMS_DUMP_AT")) : 120;
    if (dump && shown == dump_at) kms_dump(dump, drawing);
    const double t3 = now_ms();
    g_kms_ms += now_ms() - t0;
    if (getenv("VK_KMS_STATS") && shown % 60 == 0)
        fprintf(stderr, "KMS: timing vsync=%.1f blit=%.1f flip=%.1f ms\n",
                t1 - t0, t2 - t1, now_ms() - t3);
}

static void set_image_cb(void *handle, const struct retro_vulkan_image *image,
                         uint32_t num_semaphores, const VkSemaphore *semaphores,
                         uint32_t src_queue_family) {
    (void)handle; (void)num_semaphores; (void)semaphores; (void)src_queue_family;
    if (!image || !image->create_info.image) return;
    pthread_mutex_lock(&g_present_lock);
    if (!g_present_paused) {
        kms_show(image->create_info.image, image->image_layout,
                 image->create_info.format, g_src_w, g_src_h);
    }
    pthread_mutex_unlock(&g_present_lock);
}
static uint32_t get_sync_index_cb(void *handle) { (void)handle; return 0; }
static uint32_t get_sync_index_mask_cb(void *handle) { (void)handle; return 1; }
static void wait_sync_index_cb(void *handle) { (void)handle; if (g_ctx.device) vkDeviceWaitIdle(g_ctx.device); }
static void set_command_buffers_cb(void *handle, uint32_t n, const VkCommandBuffer *cmd) { (void)handle; (void)n; (void)cmd; }
static void lock_queue_cb(void *handle) { (void)handle; pthread_mutex_lock(&g_queue_lock); }
static void unlock_queue_cb(void *handle) { (void)handle; pthread_mutex_unlock(&g_queue_lock); }
static void set_signal_semaphore_cb(void *handle, VkSemaphore sem) { (void)handle; (void)sem; }


static bool has_device_ext(VkPhysicalDevice p, const char *name) {
    uint32_t n = 0;
    vkEnumerateDeviceExtensionProperties(p, NULL, &n, NULL);
    VkExtensionProperties *e = calloc(n, sizeof(*e));
    vkEnumerateDeviceExtensionProperties(p, NULL, &n, e);
    bool found = false;
    for (uint32_t i = 0; i < n; i++) if (!strcmp(e[i].extensionName, name)) found = true;
    free(e);
    return found;
}


static bool skip_feature(const char *what) {
    const char *s = getenv("VKTEST_SKIP");
    return s && strstr(s, what) != NULL;
}

static bool create_device_full(void) {
    VkPhysicalDeviceFeatures2 f2 = {0};
    VkPhysicalDeviceVulkan11Features f11 = {0};
    VkPhysicalDeviceVulkan12Features f12 = {0};
    VkPhysicalDeviceVulkan13Features f13 = {0};
    VkPhysicalDeviceCustomBorderColorFeaturesEXT fcb = {0};
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT fed = {0};
    VkPhysicalDeviceIndexTypeUint8FeaturesEXT fiu = {0};
    VkPhysicalDevicePipelineCreationCacheControlFeaturesEXT fpc = {0};
    VkPhysicalDeviceAddressBindingReportFeaturesEXT fabr = {0};
    f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    f11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    fcb.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT;
    fed.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT;
    fiu.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INDEX_TYPE_UINT8_FEATURES_EXT;
    fpc.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES_EXT;
    fabr.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ADDRESS_BINDING_REPORT_FEATURES_EXT;

    /* Chain only the extension feature structs whose extension exists. */
    f2.pNext = &f11; f11.pNext = &f12; f12.pNext = &f13;
    void **tail = &f13.pNext;
    if (!skip_feature("border") && has_device_ext(g_phys, VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME)) { *tail = &fcb; tail = &fcb.pNext; }
    if (!skip_feature("dyn") && has_device_ext(g_phys, VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME)) { *tail = &fed; tail = &fed.pNext; }
    if (!skip_feature("uint8") && has_device_ext(g_phys, VK_EXT_INDEX_TYPE_UINT8_EXTENSION_NAME)) { *tail = &fiu; tail = &fiu.pNext; }
    if (!skip_feature("pcache") && has_device_ext(g_phys, VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME)) { *tail = &fpc; tail = &fpc.pNext; }
    if (has_device_ext(g_phys, VK_EXT_DEVICE_ADDRESS_BINDING_REPORT_EXTENSION_NAME)) {
        fabr.reportAddressBinding = VK_TRUE;
        *tail = &fabr; tail = &fabr.pNext;
    }
    *tail = NULL;
    vkGetPhysicalDeviceFeatures2(g_phys, &f2);
    if (skip_feature("timeline")) f12.timelineSemaphore = VK_FALSE;
    if (skip_feature("bda")) f12.bufferDeviceAddress = VK_FALSE;
    if (skip_feature("descriptor")) {
        f12.descriptorIndexing = VK_FALSE;
        f12.shaderSampledImageArrayNonUniformIndexing = VK_FALSE;
        f12.descriptorBindingVariableDescriptorCount = VK_FALSE;
        f12.runtimeDescriptorArray = VK_FALSE;
    }

    const char *want[] = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME,
        VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME, VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME,
        VK_EXT_SHADER_STENCIL_EXPORT_EXTENSION_NAME, VK_EXT_TOOLING_INFO_EXTENSION_NAME,
        VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME, VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME,
        VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME, VK_EXT_INDEX_TYPE_UINT8_EXTENSION_NAME,
        VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME,
        VK_EXT_DEVICE_ADDRESS_BINDING_REPORT_EXTENSION_NAME,
        VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME,
        VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
        VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME, NULL
    };
    const char *exts[32];
    uint32_t ne = 0;
    for (int i = 0; want[i]; i++) {
        if (skip_feature("timeline") && !strcmp(want[i], VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME)) continue;
        if (skip_feature("border") && !strcmp(want[i], VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME)) continue;
        if (skip_feature("dyn") && !strcmp(want[i], VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME)) continue;
        if (skip_feature("uint8") && !strcmp(want[i], VK_EXT_INDEX_TYPE_UINT8_EXTENSION_NAME)) continue;
        if (skip_feature("pcache") && !strcmp(want[i], VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME)) continue;
        if (has_device_ext(g_phys, want[i])) exts[ne++] = want[i];
    }
    fprintf(stderr, "enabling %u device extensions\n", ne);
    for (uint32_t i = 0; i < ne; i++) fprintf(stderr, "  %s\n", exts[i]);

    uint32_t qn = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g_phys, &qn, NULL);
    VkQueueFamilyProperties *q = calloc(qn, sizeof(*q));
    vkGetPhysicalDeviceQueueFamilyProperties(g_phys, &qn, q);
    uint32_t family = 0;
    for (uint32_t i = 0; i < qn; i++) if (q[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { family = i; break; }
    free(q);
    float pri = 1.0f;
    VkDeviceQueueCreateInfo qci = {0};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = family; qci.queueCount = 1; qci.pQueuePriorities = &pri;
    VkDeviceCreateInfo dci = {0};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext = &f2;
    dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = ne; dci.ppEnabledExtensionNames = exts;
    VkDevice dev = VK_NULL_HANDLE;
    VkResult r = vkCreateDevice(g_phys, &dci, NULL, &dev);
    fprintf(stderr, "vkCreateDevice(full): %d device=%p\n", r, (void *)dev);
    if (r) return false;
    VkQueue queue = VK_NULL_HANDLE;
    vkGetDeviceQueue(dev, family, 0, &queue);
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.gpu = g_phys; g_ctx.device = dev; g_ctx.queue = queue;
    g_ctx.queue_family_index = family;
    g_ctx.presentation_queue = queue;
    g_ctx.presentation_queue_family_index = family;
    return true;
}


/* ---- app settings --------------------------------------------------------- */
/*
 * userdata/config/neroli.conf (NEROLI_CONFIG), "key = value" per line.  The
 * citra_* keys are the core's libretro variables (served by GET_VARIABLE; a
 * change sets GET_VARIABLE_UPDATE so the core re-reads them); app_* are the
 * frontend's own.  Select+Start opens the menu in a game, Start in the picker.
 */
enum { SEC_DISPLAY, SEC_SYSTEM, SEC_AUDIO, SEC_INPUT, SEC_APP };
static const char *const g_section_zh[] = {"显示", "系统", "音频", "输入", "应用"};
static const char *const g_section_en[] = {"Display", "System", "Audio", "Input", "App"};
static int g_zh = 1;   /* the UI's language, from BananaOS's (zh-cn -> Chinese) */

struct settings_option {
    const char *key;
    const char *label_zh, *label_en;
    const char *const *values;
    const char *const *names_zh;
    const char *const *names_en;
    int count;
    int value;
    int section;
};

static const char *const res_values[] = {"1", "1.5", "2", "3"};
static const char *const res_names[] = {"1x", "1.5x", "2x", "3x"};
static const char *const filter_values[] = {"none", "Bicubic", "ScaleForce", "xBRZ", "MMPX"};
static const char *const filter_names[] = {"关闭", "双三次", "ScaleForce", "xBRZ", "MMPX"};
static const char *const filter_names_en[] = {"None", "Bicubic", "ScaleForce", "xBRZ", "MMPX"};
static const char *const model_values[] = {"New 3DS", "Old 3DS"};
static const char *const model_names[] = {"新 3DS", "原版 3DS"};
static const char *const region_values[] = {"Auto", "Japan", "USA", "Europe", "Australia", "China", "Korea", "Taiwan"};
static const char *const region_names[] = {"自动", "日本", "美国", "欧洲", "澳洲", "中国", "韩国", "台湾"};
static const char *const language_values[] = {
    "English", "Japanese", "French", "Spanish", "German", "Italian",
    "Dutch", "Portuguese", "Russian", "Korean", "Traditional Chinese", "Simplified Chinese"};
static const char *const language_names[] = {
    "英语", "日语", "法语", "西班牙语", "德语", "意大利语",
    "荷兰语", "葡萄牙语", "俄语", "韩语", "繁体中文", "简体中文"};
static const char *const clock_values[] = {"50", "75", "100", "125", "150", "200"};
static const char *const clock_names[] = {"50%", "75%", "100%", "125%", "150%", "200%"};
static const char *const toggle_values[] = {"enabled", "disabled"};
static const char *const toggle_names[] = {"开", "关"};
static const char *const toggle_names_en[] = {"Enabled", "Disabled"};
static const char *const audio_values[] = {"hle", "lle", "lle_multithread"};
static const char *const audio_names[] = {"HLE（快速）", "LLE（精确）", "LLE（多线程）"};
static const char *const audio_names_en[] = {"HLE (fast)", "LLE (accurate)", "LLE (multithreaded)"};
static const char *const analog_values[] = {"c_stick_and_touchscreen", "touchscreen_pointer", "c_stick"};
static const char *const analog_names[] = {"C 摇杆+触摸", "触摸指针", "C 摇杆"};
static const char *const analog_names_en[] = {"C-stick + touch", "Touch pointer", "C-stick"};
static const char *const deadzone_values[] = {"0", "5", "10", "15", "20", "30"};
static const char *const deadzone_names[] = {"0%", "5%", "10%", "15%", "20%", "30%"};
static const char *const app_values[] = {"off", "on"};
static const char *const app_names[] = {"关", "开"};
static const char *const app_names_en[] = {"Off", "On"};
static const char *const action_values[] = {"go"};
static const char *const action_names[] = {"按 A"};
static const char *const action_names_en[] = {"Press A"};
static const char *const touch_names[] = {"4 秒后隐藏", "常亮"};
static const char *const touch_names_en[] = {"On (4 s)", "Off (always)"};
#define SETTING_COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* Set by the config loader; read by the IMU thread. */
static volatile int g_gravity_invert_lr;

static struct settings_option g_settings[] = {
    {"citra_resolution_factor", "分辨率(上)", "Resolution (top)", res_values, res_names, res_names,
     SETTING_COUNT(res_values), 0, SEC_DISPLAY},
    {"citra_bottom_resolution_factor", "分辨率(下)", "Resolution (bottom)", res_values, res_names,
     res_names, SETTING_COUNT(res_values), 0, SEC_DISPLAY},
    {"citra_dynamic_resolution", "动态分辨率", "Dynamic resolution", toggle_values, toggle_names,
     toggle_names_en, SETTING_COUNT(toggle_values), 1, SEC_DISPLAY},
    {"citra_target_scale_cap", "目标分辨率上限", "Target resolution cap", toggle_values, toggle_names,
     toggle_names_en, SETTING_COUNT(toggle_values), 1, SEC_DISPLAY},
    {"citra_late_gpu_completion", "GPU 晚完成", "Late GPU completion", toggle_values, toggle_names,
     toggle_names_en, SETTING_COUNT(toggle_values), 1, SEC_DISPLAY},
    {"citra_output_resolution_cap", "输出上限 2x (重启)", "Output cap 2x (restart)", toggle_values,
     toggle_names, toggle_names_en, SETTING_COUNT(toggle_values), 1, SEC_DISPLAY},
    {"citra_texture_filter", "纹理过滤", "Texture filter", filter_values, filter_names,
     filter_names_en, SETTING_COUNT(filter_values), 0, SEC_DISPLAY},
    {"citra_is_new_3ds", "3DS 机型", "3DS model", model_values, model_names, model_values,
     SETTING_COUNT(model_values), 0, SEC_SYSTEM},
    {"citra_region_value", "区域", "Region", region_values, region_names, region_values,
     SETTING_COUNT(region_values), 0, SEC_SYSTEM},
    {"citra_language_value", "语言", "Language", language_values, language_names,
     language_values, SETTING_COUNT(language_values), 0, SEC_SYSTEM},
    {"citra_cpu_clock_percentage", "CPU 频率", "CPU clock", clock_values, clock_names,
     clock_names, SETTING_COUNT(clock_values), 2, SEC_SYSTEM},
    {"citra_use_cpu_jit", "CPU JIT", "CPU JIT", toggle_values, toggle_names, toggle_names_en,
     SETTING_COUNT(toggle_values), 0, SEC_SYSTEM},
    {"citra_use_disk_shader_cache", "着色器缓存", "Shader cache", toggle_values, toggle_names,
     toggle_names_en, SETTING_COUNT(toggle_values), 0, SEC_SYSTEM},
    {"citra_audio_emulation", "音频模拟", "Audio emulation", audio_values, audio_names,
     audio_names_en, SETTING_COUNT(audio_values), 0, SEC_AUDIO},
    {"citra_analog_function", "右摇杆", "Right stick", analog_values, analog_names,
     analog_names_en, SETTING_COUNT(analog_values), 0, SEC_INPUT},
    {"citra_analog_deadzone", "摇杆死区", "Deadzone", deadzone_values, deadzone_names,
     deadzone_names, SETTING_COUNT(deadzone_values), 3, SEC_INPUT},
    {"citra_enable_touch_pointer_timeout", "触摸光标", "Touch cursor", toggle_values,
     touch_names, touch_names_en, 2, 0, SEC_INPUT},
    {"app_motion_test", "体感测试 (A)", "Motion test (A)", action_values, action_names,
     action_names_en, 1, 0, SEC_INPUT},
    {"app_gravity_cal", "重力校准 (A)", "Gravity cal (A)", action_values, action_names,
     action_names_en, 1, 0, SEC_INPUT},
    {"app_gravity_invert_lr", "重力左右反转", "Gravity L/R flip", app_values, app_names,
     app_names_en, 2, 1, SEC_INPUT},
    {"app_gravity_reset", "重置重力校准 (A)", "Reset gravity cal (A)", action_values,
     action_names, action_names_en, 1, 0, SEC_INPUT},
    {"app_swap_screens", "交换面板", "Swap panels", app_values, app_names, app_names_en,
     SETTING_COUNT(app_values), 0, SEC_APP},
    {"app_stretch", "拉伸填满", "Stretch", app_values, app_names, app_names_en,
     SETTING_COUNT(app_values), 0, SEC_APP},
    {"app_show_fps", "帧数显示", "Show FPS", app_values, app_names, app_names_en,
     SETTING_COUNT(app_values), 0, SEC_APP},
    {"app_low_latency", "低延迟模式", "Low latency", app_values, app_names, app_names_en,
     SETTING_COUNT(app_values), 0, SEC_APP},
};
#define SETTING_TOTAL ((int)(sizeof(g_settings) / sizeof(g_settings[0])))

struct tr_pair { const char *zh, *en; };
static const struct tr_pair g_tr[] = {
    {"关闭", "None"}, {"开", "Enabled"}, {"关", "Disabled"},
    {"roms/3ds 里没有游戏", "No games in roms/3ds"},
    {"把 .3ds、.cci 或 .cxi 游戏放进去再试", "Put .3ds, .cci or .cxi games there and try again"},
    {"Nintendo 3DS - 选择游戏", "Nintendo 3DS - choose a game"},
    {"Nintendo 3DS - 游戏", "Nintendo 3DS - Games"},
    {"今天%s", "Today %s"}, {"昨天%s", "Yesterday %s"},
    {"正在读取", "Loading save"}, {"请稍候…", "Please wait…"},
    {"上下选择   A 启动   START 设置   B 返回", "UP/DOWN choose   A start   START settings   B back"},
    {"核心不支持存档", "The core has no save states"}, {"内存不足", "Out of memory"},
    {"保存失败", "Save failed"}, {"无法写入存档", "Cannot write the save"},
    {"存档写入不完整", "The save was not written completely"},
    {"已保存到槽位 %d（%d MB）", "Saved to slot %d (%d MB)"},
    {"这个槽位是空的", "This slot is empty"}, {"读取存档失败", "Cannot read the save"},
    {"已读取槽位 %d", "Loaded slot %d"}, {"核心拒绝了存档", "The core refused the save"},
    {"槽位 %d", "Slot %d"}, {"A 覆盖这个槽位", "A: overwrite this slot"},
    {"A 保存到这里", "A: save here"}, {"A 读取这个槽位", "A: load this slot"},
    {"已暂停", "Paused"}, {"本次游戏", "This session"}, {"最后存档", "Last save"},
    {"还没有存档", "None yet"},
    {"按功能键或 Select+Start 打开这个菜单", "Press the function key or Select+Start to open this menu"},
    {"继续", "Resume"}, {"返回", "Back"}, {"选择", "Select"}, {"保存", "Save"},
    {"读取", "Load"}, {"打开", "Open"}, {"音量", "Volume"}, {"主菜单", "Main menu"},
    {"继续游戏", "Resume"}, {"保存游戏", "Save"}, {"读取游戏", "Load"},
    {"快捷设置", "Quick settings"}, {"重启游戏", "Restart"}, {"退出游戏", "Quit"},
    {"或按 B", "or press B"}, {"8 个槽位", "8 slots"},
    {"最近: 槽位 %d", "last: slot %d"}, {"音量、亮度、设置", "volume, brightness, settings"},
    {"从头开始", "from the start"}, {"回到货架", "to the shelf"}, {"亮度", "Brightness"},
    {"%s  槽位 %d/%d", "%s  slot %d/%d"}, {"最后", "LAST"}, {"空", "Empty"},
    {"游戏设置", "Game settings"},
    {"分辨率、机型、语言、音频、输入…", "resolution, model, language, audio, input…"},
    {"有的核心选项下次进游戏才生效", "some core options apply on the next game"},
    {"覆盖存档", "Overwrite save"}, {"退出到货架？", "Quit to the shelf?"},
    {"从头重启游戏？", "Restart the game from the start?"},
    {"覆盖这个槽位？", "Overwrite this slot?"},
    {"没有保存的进度会丢失", "Unsaved progress will be lost"},
    {"当前进度不会保存", "The current progress will not be saved"},
    {"槽位 %d 的存档会被替换", "The save in slot %d will be replaced"},
    {"退出", "Quit"}, {"重启", "Restart"}, {"覆盖", "Overwrite"}, {"取消", "Cancel"},
    {"NEROLI 设置", "NEROLI SETTINGS"},
    {"上下选择   左右修改   B 保存退出", "UP/DOWN choose   LEFT/RIGHT change   B save & close"},
    {"已校准", "Calibrated"}, {"未校准", "Not calibrated"}, {"仅游戏内", "In game only"},
    {"重力感应校准", "Gravity sensor calibration"},
    {"请将主机水平放置，屏幕朝上", "Lay the console flat, screen up"},
    {"保持不动，%d 秒后采样...", "Hold still, sampling in %d s..."},
    {"采样中...", "Sampling..."}, {"校准完成", "Calibrated"},
    {"校准失败", "Calibration failed"}, {"请重试", "Try again"},
    {"检测到移动，请重试", "Movement detected, try again"},
    {"请进入游戏后校准", "Start a game to calibrate"},
    {"体感测试", "Motion test"},
    {"重力左右翻转", "Gravity L/R flip"}, {"重力校准", "Gravity calibration"},
    {"陀螺仪映射", "Gyro mapping"},
    {"陀螺仪映射 (-X, -Z, -Y)", "Gyro mapping (-X, -Z, -Y)"},
    {"重力 X/Z (3DS)", "Gravity X/Z (3DS)"},
    {"陀螺仪 Z/X (3DS)", "Gyro Z/X (3DS)"},
    {"加速度计 libretro", "Accel libretro"},
    {"加速度计 3DS", "Accel 3DS"},
    {"陀螺仪 libretro", "Gyro libretro"},
    {"陀螺仪 3DS", "Gyro 3DS"},
    {"平放时重力点居中；转动/倾斜主机观察圆点，B 返回", "Gravity dot is centered when flat; turn/tilt the console and watch the dots, B back"},
    {"加速度计 (g)", "Accelerometer (g)"}, {"陀螺仪 (°/s)", "Gyroscope (°/s)"},
    {"移动主机，观察左右转动/倾斜时变化的轴；B 返回", "Move the console and watch which axes change; B back"},
};

static const char *Tr(const char *zh) {
    if (g_zh) return zh;
    for (int i = 0; i < (int)(sizeof(g_tr) / sizeof(g_tr[0])); i++)
        if (!strcmp(g_tr[i].zh, zh)) return g_tr[i].en;
    return zh;
}

static int g_config_changed;   /* tell the core GET_VARIABLE_UPDATE once */
static int g_config_dirty;     /* the file needs writing */
static volatile sig_atomic_t g_open_settings;

static int option_find(const char *key) {
    for (int i = 0; i < SETTING_TOTAL; i++)
        if (!strcmp(g_settings[i].key, key)) return i;
    return -1;
}

static int app_flag(const char *key) {
    const int i = option_find(key);
    return i >= 0 && g_settings[i].value == 1;
}

static void option_set(int i, int value) {
    if (i < 0 || i >= SETTING_TOTAL) return;
    const int count = g_settings[i].count;
    if (value < 0) value = count - 1;
    if (value >= count) value = 0;
    if (g_settings[i].value == value) return;
    g_settings[i].value = value;
    g_config_dirty = 1;
    if (!strcmp(g_settings[i].key, "app_gravity_invert_lr"))
        g_gravity_invert_lr = value == 1;
    if (!strncmp(g_settings[i].key, "citra_", 6)) g_config_changed = 1;
    fprintf(stderr, "SETTINGS: %s = %s\n", g_settings[i].key, g_settings[i].values[value]);
}

static const char *config_path(void) {
    const char *path = getenv("NEROLI_CONFIG");
    return (path && *path) ? path : "neroli.conf";
}

static char *trim_ws(char *text) {
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') text++;
    char *end = text + strlen(text);
    while (end > text && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n'))
        *--end = '\0';
    return text;
}

static void config_load(void) {
    FILE *f = fopen(config_path(), "r");
    if (!f) {
        fprintf(stderr, "SETTINGS: %s not there, defaults\n", config_path());
        return;
    }
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = trim_ws(line);
        char *value = trim_ws(eq + 1);
        const int i = option_find(key);
        if (i < 0) continue;
        for (int v = 0; v < g_settings[i].count; v++)
            if (!strcmp(g_settings[i].values[v], value)) g_settings[i].value = v;
    }
    fclose(f);
    g_gravity_invert_lr = app_flag("app_gravity_invert_lr");
    fprintf(stderr, "SETTINGS: loaded %s\n", config_path());
}

static void config_save(void) {
    const char *path = config_path();
    char dir[512];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = '\0';
        mkdir(dir, 0755);   /* its parents are made by the installer */
    }
    FILE *f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "SETTINGS: cannot write %s: %s\n", path, strerror(errno));
        return;
    }
    fprintf(f, "# Neroli app settings.  citra_* are the core's libretro variables;\n"
               "# app_* are the frontend's own.  Written by the in-game menu.\n");
    for (int i = 0; i < SETTING_TOTAL; i++)
        fprintf(f, "%s = %s\n", g_settings[i].key, g_settings[i].values[g_settings[i].value]);
    fclose(f);
    g_config_dirty = 0;
    fprintf(stderr, "SETTINGS: wrote %s\n", path);
}
static void lang_load(void) {
    char code[32] = "";
    const char *env = getenv("NEROLI_LANG");
    if (env && *env) {
        snprintf(code, sizeof(code), "%s", env);
    } else {
        FILE *f = fopen("/data/banana/settings.conf", "r");
        if (f) {
            char line[256];
            while (fgets(line, sizeof(line), f)) {
                char *eq = strchr(line, '=');
                if (!eq) continue;
                *eq = '\0';
                if (!strcmp(trim_ws(line), "language")) {
                    snprintf(code, sizeof(code), "%s", trim_ws(eq + 1));
                    break;
                }
            }
            fclose(f);
        }
    }
    if (code[0]) g_zh = strncmp(code, "zh", 2) == 0;
    fprintf(stderr, "UI: language %s (%s)\n", code[0] ? code : "?", g_zh ? "zh" : "en");
}



/* ---- motion sensor --------------------------------------------------------
 * The RG DS has an InvenSense ICM-42607-P on i2c-2 at 0x68.  The 7.2.7-banana
 * kernel has no driver for it (the board DTS only carries a comment), so read
 * it directly here and hand samples to the core through the libretro sensor
 * interface.  The chip is configured for 400 Hz output and polled at 100 Hz.
 * The device's mount matrix (-X, Y, -Z) turns chip axes into libretro's
 * X=right, Y=up, Z=toward-the-user axes.
 */
#define IMU_ADDR 0x68
#define IMU_REG_WHOAMI 0x75
#define IMU_REG_DATA 0x0B
#define IMU_REG_PWR_MGMT0 0x1F
#define IMU_REG_GYRO_CONFIG0 0x20
#define IMU_REG_ACCEL_CONFIG0 0x21

static int imu_fd = -1;
static int imu_ok;
static pthread_t imu_thread;
static volatile int imu_run;
static pthread_mutex_t imu_lock = PTHREAD_MUTEX_INITIALIZER;
static float imu_accel[3] = {0.0f, 0.0f, 1.0f};
static float imu_accel_raw[3] = {0.0f, 0.0f, 1.0f};
static float imu_gyro[3];
static float imu_cal[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
static float imu_cal_scale = 1.0f;
static int imu_cal_valid;
static void imu_cal_path(char *out, size_t n) {
    const char *cfg = getenv("NEROLI_CONFIG");
    if (!cfg || !*cfg) cfg = "neroli.conf";
    snprintf(out, n, "%s", cfg);
    char *slash = strrchr(out, '/');
    if (slash) snprintf(slash + 1, n - (size_t)(slash + 1 - out), "gravity.cal");
    else snprintf(out, n, "gravity.cal");
}

static void imu_cal_load(void) {
    char path[600];
    imu_cal_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) {
        imu_cal_valid = 0;
        return;
    }
    float m[9], sc = 1.0f;
    int got_m = 0, got_s = 0;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == 'm' && sscanf(line + 1, "%f %f %f %f %f %f %f %f %f",
                                     &m[0], &m[1], &m[2], &m[3], &m[4], &m[5],
                                     &m[6], &m[7], &m[8]) == 9)
            got_m = 1;
        else if (line[0] == 's' && sscanf(line + 1, "%f", &sc) == 1)
            got_s = 1;
    }
    fclose(f);
    if (!got_m || !got_s || !isfinite(sc) || sc <= 0.0f) {
        fprintf(stderr, "GRAVITY: ignoring bad calibration file %s\n", path);
        imu_cal_valid = 0;
        return;
    }
    for (int i = 0; i < 9; i++) {
        if (!isfinite(m[i])) {
            imu_cal_valid = 0;
            return;
        }
    }
    pthread_mutex_lock(&imu_lock);
    memcpy(imu_cal, m, sizeof imu_cal);
    imu_cal_scale = sc;
    pthread_mutex_unlock(&imu_lock);
    imu_cal_valid = 1;
    fprintf(stderr, "GRAVITY: loaded %s (scale %.4f)\n", path, sc);
}

static int imu_cal_save(void) {
    char path[600];
    imu_cal_path(path, sizeof path);
    FILE *f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "GRAVITY: cannot write %s: %s\n", path, strerror(errno));
        return -1;
    }
    fprintf(f, "# Neroli gravity calibration v1 (row-major rotation, then scale)\n");
    fprintf(f, "m %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
            imu_cal[0], imu_cal[1], imu_cal[2], imu_cal[3], imu_cal[4], imu_cal[5],
            imu_cal[6], imu_cal[7], imu_cal[8]);
    fprintf(f, "s %.9g\n", imu_cal_scale);
    fclose(f);
    imu_cal_valid = 1;
    fprintf(stderr, "GRAVITY: saved %s (scale %.4f)\n", path, imu_cal_scale);
    return 0;
}

static void imu_cal_reset(void) {
    char path[600];
    imu_cal_path(path, sizeof path);
    pthread_mutex_lock(&imu_lock);
    const float ident[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    memcpy(imu_cal, ident, sizeof imu_cal);
    imu_cal_scale = 1.0f;
    pthread_mutex_unlock(&imu_lock);
    imu_cal_valid = 0;
    unlink(path);
    fprintf(stderr, "GRAVITY: reset %s\n", path);
}

static int imu_sample_raw(float out[3]) {
    if (!imu_ok) return 0;
    pthread_mutex_lock(&imu_lock);
    memcpy(out, imu_accel_raw, sizeof imu_accel_raw);
    pthread_mutex_unlock(&imu_lock);
    return 1;
}

static int imu_get_live(float accel[3], float gyro[3]) {
    if (!imu_ok) return 0;
    pthread_mutex_lock(&imu_lock);
    memcpy(accel, imu_accel, sizeof imu_accel);
    memcpy(gyro, imu_gyro, sizeof imu_gyro);
    pthread_mutex_unlock(&imu_lock);
    return 1;
}

/* Build a rotation that maps the measured gravity direction to libretro +Z
 * and a uniform scale that makes the measured magnitude 1 g. */
static int imu_make_level(const float avg[3], float out[9], float *scale_out) {
    const float len = sqrtf(avg[0] * avg[0] + avg[1] * avg[1] + avg[2] * avg[2]);
    if (!isfinite(len) || len < 0.5f || len > 1.5f) return -1;
    const float n[3] = {avg[0] / len, avg[1] / len, avg[2] / len};
    const float dot = n[2];
    if (dot < -0.95f) return -1; /* upside down: cannot level meaningfully */
    float r[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    if (dot < 0.9999f) {
        /* n x (0,0,1) */
        float cx = n[1], cy = -n[0], cz = 0.0f;
        const float cl = sqrtf(cx * cx + cy * cy);
        if (cl > 1e-6f) {
            cx /= cl; cy /= cl;
            const float angle = acosf(fmaxf(-1.0f, fminf(1.0f, dot)));
            const float sn = sinf(angle), cs = cosf(angle), tc = 1.0f - cs;
            r[0] = tc * cx * cx + cs;
            r[1] = tc * cx * cy - sn * cz;
            r[2] = tc * cx * cz + sn * cy;
            r[3] = tc * cx * cy + sn * cz;
            r[4] = tc * cy * cy + cs;
            r[5] = tc * cy * cz - sn * cx;
            r[6] = tc * cx * cz - sn * cy;
            r[7] = tc * cy * cz + sn * cx;
            r[8] = tc * cz * cz + cs;
        }
    }
    memcpy(out, r, sizeof r);
    *scale_out = 1.0f / len;
    return 0;
}

static int imu_read(int fd, uint8_t reg, uint8_t *buf, size_t len) {
    struct i2c_msg msgs[2] = {
        { .addr = IMU_ADDR, .flags = 0, .len = 1, .buf = &reg },
        { .addr = IMU_ADDR, .flags = I2C_M_RD, .len = (uint16_t)len, .buf = buf },
    };
    struct i2c_rdwr_ioctl_data xfer = { .msgs = msgs, .nmsgs = 2 };
    return ioctl(fd, I2C_RDWR, &xfer) == 2 ? 0 : -1;
}

static int imu_write(int fd, uint8_t reg, const uint8_t *data, size_t len) {
    uint8_t buf[16];
    if (len + 1 > sizeof buf) return -1;
    buf[0] = reg;
    memcpy(buf + 1, data, len);
    struct i2c_msg msg = { .addr = IMU_ADDR, .flags = 0, .len = (uint16_t)(len + 1), .buf = buf };
    struct i2c_rdwr_ioctl_data xfer = { .msgs = &msg, .nmsgs = 1 };
    return ioctl(fd, I2C_RDWR, &xfer) == 1 ? 0 : -1;
}

static void *imu_thread_fn(void *arg) {
    const int fd = (int)(intptr_t)arg;
    int first = 1;
    (void)pthread_setname_np(pthread_self(), "neroli-imu");
    /* The gyro needs a little more than 20 ms after leaving power-down; reading
     * immediately can return the reset 0x7fff on all three axes for one frame. */
    usleep(100000);
    while (imu_run) {
        uint8_t d[12];
        if (imu_read(fd, IMU_REG_DATA, d, sizeof d) == 0) {
            const float acc_scale = 1.0f / 16384.0f;          /* +/-2 g */
            const float gyro_scale = (float)M_PI / (180.0f * 16.4f); /* +/-2000 dps, rad/s */
            float ax = -(float)(int16_t)((d[0] << 8) | d[1]) * acc_scale;
            float ay = (float)(int16_t)((d[2] << 8) | d[3]) * acc_scale;
            float az = -(float)(int16_t)((d[4] << 8) | d[5]) * acc_scale;
            float gx = -(float)(int16_t)((d[6] << 8) | d[7]) * gyro_scale;
            float gy = (float)(int16_t)((d[8] << 8) | d[9]) * gyro_scale;
            float gz = -(float)(int16_t)((d[10] << 8) | d[11]) * gyro_scale;
            pthread_mutex_lock(&imu_lock);
            imu_accel_raw[0] = ax; imu_accel_raw[1] = ay; imu_accel_raw[2] = az;
            float cx = (imu_cal[0] * ax + imu_cal[1] * ay + imu_cal[2] * az) * imu_cal_scale;
            float cy = (imu_cal[3] * ax + imu_cal[4] * ay + imu_cal[5] * az) * imu_cal_scale;
            float cz = (imu_cal[6] * ax + imu_cal[7] * ay + imu_cal[8] * az) * imu_cal_scale;
            if (g_gravity_invert_lr) cx = -cx;
            imu_accel[0] = cx; imu_accel[1] = cy; imu_accel[2] = cz;
            imu_gyro[0] = gx; imu_gyro[1] = gy; imu_gyro[2] = gz;
            pthread_mutex_unlock(&imu_lock);
            if (first) {
                first = 0;
                fprintf(stderr, "MOTION: first sample accel %.3f %.3f %.3f g gyro %.3f %.3f %.3f rad/s\n",
                        ax, ay, az, gx, gy, gz);
            }
        }
        usleep(10000);
    }
    return NULL;
}

static void motion_init(void) {
    imu_cal_load();
    const char *bus = getenv("NEROLI_IMU");
    if (bus && (!strcmp(bus, "0") || !strcmp(bus, "off"))) {
        fprintf(stderr, "MOTION: disabled by NEROLI_IMU\n");
        return;
    }
    if (!bus || !*bus) bus = "/dev/i2c-2";
    int fd = open(bus, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "MOTION: cannot open %s: %s\n", bus, strerror(errno));
        return;
    }
    uint8_t id = 0;
    if (imu_read(fd, IMU_REG_WHOAMI, &id, 1) != 0 || (id != 0x60 && id != 0x67)) {
        fprintf(stderr, "MOTION: no ICM-42607-P at %s (WHO_AM_I 0x%02x)\n", bus, id);
        close(fd);
        return;
    }
    const uint8_t cfg[2] = {0x07, 0x67}; /* 400 Hz, gyro +/-2000 dps, accel +/-2 g */
    const uint8_t pwr = 0x0F;            /* accel and gyro low-noise */
    if (imu_write(fd, IMU_REG_GYRO_CONFIG0, cfg, sizeof cfg) != 0 ||
        imu_write(fd, IMU_REG_PWR_MGMT0, &pwr, 1) != 0) {
        fprintf(stderr, "MOTION: IMU configuration failed: %s\n", strerror(errno));
        close(fd);
        return;
    }
    usleep(20000);
    imu_fd = fd;
    imu_ok = 1;
    imu_run = 1;
    if (pthread_create(&imu_thread, NULL, imu_thread_fn, (void *)(intptr_t)fd) != 0) {
        fprintf(stderr, "MOTION: cannot start sensor thread\n");
        imu_run = 0;
        imu_ok = 0;
        imu_fd = -1;
        close(fd);
        return;
    }
    fprintf(stderr, "MOTION: ICM-42607-P at %s, WHO_AM_I 0x%02x\n", bus, id);
}

static void motion_shutdown(void) {
    if (imu_run) {
        imu_run = 0;
        pthread_join(imu_thread, NULL);
    }
    if (imu_fd >= 0) {
        const uint8_t off = 0;
        imu_write(imu_fd, IMU_REG_PWR_MGMT0, &off, 1);
        close(imu_fd);
        imu_fd = -1;
    }
    imu_ok = 0;
}

static bool motion_set_state(unsigned port, enum retro_sensor_action action, unsigned rate) {
    if (port != 0) return false;
    switch (action) {
    case RETRO_SENSOR_ACCELEROMETER_ENABLE:
        if (!imu_ok) return false;
        fprintf(stderr, "MOTION: accelerometer enabled at %u Hz\n", rate);
        return true;
    case RETRO_SENSOR_ACCELEROMETER_DISABLE: return true;
    case RETRO_SENSOR_GYROSCOPE_ENABLE:
        if (!imu_ok) return false;
        fprintf(stderr, "MOTION: gyroscope enabled at %u Hz\n", rate);
        return true;
    case RETRO_SENSOR_GYROSCOPE_DISABLE: return true;
    default: return false;
    }
}

static float motion_get_input(unsigned port, unsigned id) {
    if (port != 0 || !imu_ok) return 0.0f;
    float value = 0.0f;
    pthread_mutex_lock(&imu_lock);
    switch (id) {
    case RETRO_SENSOR_ACCELEROMETER_X: value = imu_accel[0]; break;
    case RETRO_SENSOR_ACCELEROMETER_Y: value = imu_accel[1]; break;
    case RETRO_SENSOR_ACCELEROMETER_Z: value = imu_accel[2]; break;
    case RETRO_SENSOR_GYROSCOPE_X: value = imu_gyro[0]; break;
    case RETRO_SENSOR_GYROSCOPE_Y: value = imu_gyro[1]; break;
    case RETRO_SENSOR_GYROSCOPE_Z: value = imu_gyro[2]; break;
    default: break;
    }
    pthread_mutex_unlock(&imu_lock);
    return value;
}

static bool env_cb(unsigned cmd, void *data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        *(const char **)data = getenv("NEROLI_SYSTEM") ? getenv("NEROLI_SYSTEM") : "/data/banana/neroli/userdata/system";
        return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char **)data = getenv("NEROLI_SAVE") ? getenv("NEROLI_SAVE") : "/data/banana/neroli/userdata/save";
        return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return true;
    case RETRO_ENVIRONMENT_SET_GEOMETRY: {
        const struct retro_game_geometry *g = data;
        if (g) { g_src_w = g->base_width; g_src_h = g->base_height; }
        fprintf(stderr, "video: geometry %ux%u\n", g_src_w, g_src_h);
        return true;
    }
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool *)data = g_config_changed != 0;
        g_config_changed = 0;
        return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: *(bool *)data = true; return true;
    case RETRO_ENVIRONMENT_GET_LANGUAGE: *(unsigned *)data = RETRO_LANGUAGE_ENGLISH; return true;
    case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE: *(int *)data = 3; return true;
    case RETRO_ENVIRONMENT_GET_SENSOR_INTERFACE: {
        struct retro_sensor_interface *si = data;
        si->set_sensor_state = motion_set_state;
        si->get_sensor_input = motion_get_input;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback *)data)->log = log_cb; return true;
    case RETRO_ENVIRONMENT_SET_HW_RENDER: {
        memcpy(&g_hw, data, sizeof(g_hw));
        fprintf(stderr, "SET_HW_RENDER context_type=%u\n", g_hw.context_type);
        return g_hw.context_type == RETRO_HW_CONTEXT_VULKAN;
    }
    case RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE: {
        g_neg = (const struct retro_hw_render_context_negotiation_interface_vulkan *)data;
        fprintf(stderr, "negotiation interface version=%u\n", g_neg ? g_neg->interface_version : 0);
        if (!g_neg) return false;
        const VkApplicationInfo *app = g_neg->get_application_info ? g_neg->get_application_info() : NULL;
        if (!create_instance(app)) return false;
        memset(&g_ctx, 0, sizeof(g_ctx));
        const char *req[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
        bool ok = create_device_full();
        (void)req;
        fprintf(stderr, "core create_device: %d device=%p queue=%p family=%u\n", ok,
                (void *)g_ctx.device, (void *)g_ctx.queue, g_ctx.queue_family_index);
        if (!ok) return false;
        memset(&g_iface, 0, sizeof(g_iface));
        g_iface.interface_type = RETRO_HW_RENDER_INTERFACE_VULKAN;
        g_iface.interface_version = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
        g_iface.instance = g_instance;
        g_iface.gpu = g_ctx.gpu ? g_ctx.gpu : g_phys;
        g_iface.device = g_ctx.device;
        g_iface.queue = g_ctx.queue;
        g_iface.queue_index = g_ctx.queue_family_index;
        g_iface.get_device_proc_addr = vkGetDeviceProcAddr;
        g_iface.get_instance_proc_addr = vkGetInstanceProcAddr;
        g_iface.set_image = set_image_cb;
        g_iface.get_sync_index = get_sync_index_cb;
        g_iface.get_sync_index_mask = get_sync_index_mask_cb;
        g_iface.wait_sync_index = wait_sync_index_cb;
        g_iface.set_command_buffers = set_command_buffers_cb;
        g_iface.lock_queue = lock_queue_cb;
        g_iface.unlock_queue = unlock_queue_cb;
        g_iface.set_signal_semaphore = set_signal_semaphore_cb;
        g_vulkan = 1;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
        if (!g_vulkan) return false;
        *(const struct retro_hw_render_interface **)data = (const struct retro_hw_render_interface *)&g_iface;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *v = data;
        const int i = option_find(v->key);
        if (i >= 0) {
            v->value = g_settings[i].values[g_settings[i].value];
            return true;
        }
        /* the rest of the core's options, fixed */
        static const char *pairs[] = {
            "citra_graphics_api", "Vulkan", "citra_use_hw_shader", "enabled",
            "citra_use_shader_jit", "enabled", "citra_render_3d", "off",
            "citra_factor_3d", "0", "citra_layout_option", "default",
            "citra_large_screen_proportion", "4.00", "citra_swap_screen", "Top",
            "citra_use_fastinterp", "enabled", "citra_input_type", "auto",
            "citra_shaders_accurate_mul", "enabled",
            "citra_screen_upscaling", "1", "citra_screen_upscaling_sharpness", "1",
            "citra_screen_upscaling_bottom", "off",
            "citra_texture_sampling", "GameControlled", "citra_custom_textures", "disabled",
            "citra_dump_textures", "disabled", "citra_swap_screen_mode", "Toggle",
            "citra_use_virtual_sd", "enabled", "citra_use_libretro_save_path", "LibRetro Default",
            "citra_enable_mouse_touchscreen", "enabled", "citra_enable_touch_touchscreen", "enabled",
            "citra_enable_touch_pointer_timeout", "disabled", "citra_enable_motion", "enabled",
            "citra_motion_sensitivity", "1.0", "citra_output_resolution_factor", "1",
            NULL, NULL };
        for (int k = 0; pairs[k]; k += 2)
            if (!strcmp(v->key, pairs[k])) { v->value = pairs[k + 1]; return true; }
        v->value = NULL;
        return false;
    }
    default: return false;
    }
}

static void video_cb(const void *data, unsigned width, unsigned height, size_t pitch) {
    g_frames++;
    if (data == RETRO_HW_FRAME_BUFFER_VALID && g_frames % 60 == 0)
        fprintf(stderr, "frame %d %ux%u\n", g_frames, width, height);
}
static snd_pcm_t *audio_pcm;
static unsigned long g_audio_frames;
static unsigned long g_audio_dropped;
static unsigned long g_audio_xruns;
static unsigned long g_audio_written;
static unsigned long g_audio_stretched;
static unsigned g_audio_rate = 32728;

/* The core's audio callbacks only copy samples into this queue.  One dedicated
 * thread runs the resampler and the ALSA writes, so the thread that drives the
 * emulator never waits on the audio device. */
#define AUDIO_QUEUE_FRAMES 8192
static int16_t aq_buf[2 * AUDIO_QUEUE_FRAMES];
static unsigned aq_head, aq_tail;
static pthread_mutex_t aq_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t aq_cond = PTHREAD_COND_INITIALIZER;
static pthread_t aq_thread;
static volatile int aq_run;

/* Audio playback follows the earlier GL frontend: resample the core's sound to
 * 48 kHz and keep a 170 ms ALSA buffer about 48 ms full. The core is paced by
 * the display, so the queue is the main audio delay: 48 ms keeps speech close
 * to the picture while leaving room for startup and shader stalls. Small clock
 * drift is absorbed by a +/-1% playback rate. When a longer emulation hitch
 * drains the buffer below 31 ms, one pitch period from the recent output is
 * inserted rather than letting ALSA underrun; a real underrun restarts with
 * silence and a fade. */
static double a_in_rate = 32728.0, a_pos;
static int16_t a_prev[2];
static int16_t a_hist[2 * 2048];
static int a_hn, a_fade, a_since, a_grain;
static snd_pcm_uframes_t a_buf;
static long a_target, a_low, a_fill;
static double a_last_ratio = 1.0;

static void audio_restart(int err) {
    static const int16_t z[2 * 1024];
    if (err) {
        g_audio_xruns++;
        fprintf(stderr, "AUDIO: xrun %lu (%s) at %lu out frames (%.2f s)\n", g_audio_xruns,
                snd_strerror(err), g_audio_written, g_audio_written / 48000.0);
        snd_pcm_recover(audio_pcm, err, 1);
    }
    a_pos = 0.0;
    a_prev[0] = a_prev[1] = 0;
    long want = a_low;
    while (want > 0) {
        snd_pcm_sframes_t n = snd_pcm_writei(audio_pcm, z, want > 1024 ? 1024 : want);
        if (n <= 0) break;
        want -= n;
    }
    a_fill = a_low - want;
    a_hn = 0;
    a_fade = 128;
    a_since = 0;
    a_grain = 0;
}

/* Write decoded output to ALSA. Partial writes are dropped when the device is
 * full; an underrun is handled by audio_restart(). */
static void a_write(const int16_t *s, int n, int real) {
    snd_pcm_sframes_t w = snd_pcm_writei(audio_pcm, s, n);
    if (w == -EPIPE || w == -ESTRPIPE) { audio_restart((int)w); return; }
    if (w < 0) w = 0;
    if (w < n) g_audio_dropped += (unsigned long)(n - w);
    a_fill += w;
    if (real) a_since += (int)w;
    g_audio_written += (unsigned long)w;
    n = (int)w;
    if (!n) return;
    if (n >= 2048) {
        memcpy(a_hist, s + 2 * (n - 2048), sizeof a_hist);
        a_hn = 2048;
        return;
    }
    if (a_hn + n > 2048) {
        int d = a_hn + n - 2048;
        memmove(a_hist, a_hist + 2 * d, 4 * (a_hn - d));
        a_hn -= d;
    }
    memcpy(a_hist + 2 * a_hn, s, 4 * n);
    a_hn += n;
}

/* Insert one pitch period of already played output, with a crossfade. */
static void audio_stretch(void) {
    enum { W = 192, KMIN = 384, KMAX = 1200 };
    static int16_t g[2 * KMAX];
    if (a_hn < KMAX + W) return;
    const int16_t *e = a_hist + 2 * a_hn, *a = e - 2 * W;
    long best = 0x7fffffff;
    int bk = 0;
    for (int k = KMIN; k <= KMAX; k += 2) {
        const int16_t *b = a - 2 * k;
        long sad = 0;
        for (int i = 0; i < 2 * W && sad < best; i += 4)
            sad += abs(a[i] - b[i]) + abs(a[i + 1] - b[i + 1]);
        sad += 16L * (abs(e[-2] - b[2 * W]) + abs(e[-1] - b[2 * W + 1]));
        if (sad < best) { best = sad; bk = k; }
    }
    memcpy(g, e - 2 * bk, 4 * bk);
    for (int ch = 0; ch < 2; ++ch) {
        int delta = e[ch - 2] - g[ch];
        for (int i = 0; i < 48; ++i) {
            int v = g[2 * i + ch] + delta * (48 - i) / 48;
            g[2 * i + ch] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }
    long before = a_fill;
    a_write(g, bk, 0);
    if (a_fill > before) {
        g_audio_stretched += (unsigned long)(a_fill - before);
        a_since = 0;
        a_grain = bk;
    }
}

static void audio_open(double rate) {
    a_in_rate = rate;
    if (snd_pcm_open(&audio_pcm, "default", SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK) < 0) {
        fprintf(stderr, "AUDIO: snd_pcm_open failed: %s\n", snd_strerror(-1));
        audio_pcm = NULL;
        return;
    }
    const bool low_latency = app_flag("app_low_latency");
    int buffer_ms = low_latency ? 85 : 170;
    const char *audio_ms = getenv("NEROLI_AUDIO_MS");
    if (audio_ms && *audio_ms) buffer_ms = atoi(audio_ms);
    if (buffer_ms < 5) buffer_ms = 5;
    if (buffer_ms > 500) buffer_ms = 500;
    snd_pcm_uframes_t bs = (snd_pcm_uframes_t)buffer_ms * 48, per = 480;
    snd_pcm_hw_params_t *hp;
    snd_pcm_hw_params_alloca(&hp);
    unsigned r = 48000;
    int ok = 0;
    if (snd_pcm_hw_params_any(audio_pcm, hp) >= 0 &&
        snd_pcm_hw_params_set_access(audio_pcm, hp, SND_PCM_ACCESS_RW_INTERLEAVED) >= 0 &&
        snd_pcm_hw_params_set_format(audio_pcm, hp, SND_PCM_FORMAT_S16_LE) >= 0 &&
        snd_pcm_hw_params_set_channels(audio_pcm, hp, 2) >= 0 &&
        snd_pcm_hw_params_set_rate_near(audio_pcm, hp, &r, 0) >= 0 && r == 48000 &&
        snd_pcm_hw_params_set_buffer_size_near(audio_pcm, hp, &bs) >= 0) {
        snd_pcm_hw_params_set_period_size_near(audio_pcm, hp, &per, 0);
        ok = snd_pcm_hw_params(audio_pcm, hp) >= 0;
    }
    if (!ok && snd_pcm_set_params(audio_pcm, SND_PCM_FORMAT_S16_LE,
                                  SND_PCM_ACCESS_RW_INTERLEAVED, 2, 48000, 1,
                                  (unsigned)buffer_ms * 1000u) < 0) {
        fprintf(stderr, "AUDIO: snd_pcm_set_params: %s\n", snd_strerror(-1));
        snd_pcm_close(audio_pcm);
        audio_pcm = NULL;
        return;
    }
    snd_pcm_get_params(audio_pcm, &a_buf, &per);
    a_target = 48 * 48;
    const char *fill_env = getenv("NEROLI_AUDIO_FILL");
    if (fill_env && *fill_env) a_target = atol(fill_env);
    if (a_target < 256) a_target = 256;
    a_low = a_target * 52 / 80;
    if (a_target > (long)a_buf / 2) {
        a_target = (long)a_buf / 2;
        a_low = a_target * 5 / 8;
    }
    /* Start only once a target-sized queue is present.  A threshold of one
     * frame starts the device on the priming silence and then immediately
     * underruns before the first video frame has produced any sound. */
    snd_pcm_sw_params_t *sp;
    snd_pcm_sw_params_alloca(&sp);
    if (snd_pcm_sw_params_current(audio_pcm, sp) >= 0) {
        snd_pcm_sw_params_set_start_threshold(audio_pcm, sp,
                                              (snd_pcm_uframes_t)a_target);
        snd_pcm_sw_params(audio_pcm, sp);
    }
    fprintf(stderr,
            "AUDIO: ALSA 48000 Hz, buffer %lu frames (%.0f ms), period %lu, target %ld ms, low %ld ms\n",
            (unsigned long)a_buf, a_buf / 48.0, (unsigned long)per, a_target / 48, a_low / 48);
    audio_restart(0);
}

/* Audio queue: resample to 48 kHz, correct clock drift toward a_target and
 * stretch when the buffer falls below a_low. */
static size_t audio_batch(const int16_t *d, size_t n) {
    if (!audio_pcm || !n) return n;
    static int16_t out[2 * 2048];
    snd_pcm_sframes_t av = snd_pcm_avail(audio_pcm);
    if (av < 0) {
        audio_restart((int)av);
        av = snd_pcm_avail(audio_pcm);
        if (av < 0) return n;
    }
    a_fill = (long)a_buf - (long)av;
    double e = (double)(a_fill - a_target) / (double)a_target;
    e = e < -1 ? -1 : e > 1 ? 1 : e;
    double rate = 1.0 + 0.01 * e;
    double step = a_in_rate / 48000.0 * rate;
    a_last_ratio = rate;
    size_t o = 0;
    double p = a_pos;
    for (;;) {
        long i = (long)(p < 0 ? -1 : p);
        if (i + 1 >= (long)n) break;
        double f = p - i;
        const int16_t *x = i < 0 ? a_prev : d + 2 * i;
        const int16_t *y = d + 2 * (i + 1);
        int l = (int)(x[0] + (y[0] - x[0]) * f);
        int r = (int)(x[1] + (y[1] - x[1]) * f);
        if (a_fade) {
            l = l * (128 - a_fade) / 128;
            r = r * (128 - a_fade) / 128;
            a_fade--;
        }
        out[2 * o] = (int16_t)l;
        out[2 * o + 1] = (int16_t)r;
        p += step;
        if (++o == 2048) {
            a_write(out, (int)o, 1);
            o = 0;
        }
    }
    a_pos = p - (double)n;
    a_prev[0] = d[2 * n - 2];
    a_prev[1] = d[2 * n - 1];
    if (o) a_write(out, (int)o, 1);
    if (a_fill < a_low && a_since >= a_grain) audio_stretch();
    return n;
}

/* Consumer side of the audio queue.  Only this thread touches the ALSA device
 * and the resampler state; the libretro callbacks just enqueue samples. */
static void pin_current_thread(int cpu);

static void *audio_thread_fn(void *arg) {
    (void)arg;
    (void)pthread_setname_np(pthread_self(), "neroli-audio");
    if (getenv("NEROLI_PIN_THREADS") && getenv("NEROLI_PIN_THREADS")[0] == '1')
        pin_current_thread(3);
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = 10;
    const int rt = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (rt != 0)
        fprintf(stderr, "AUDIO: SCHED_FIFO failed: %s (still running)\n", strerror(rt));
    int16_t in[2 * 1024];
    while (aq_run) {
        pthread_mutex_lock(&aq_lock);
        while (aq_run && aq_head == aq_tail)
            pthread_cond_wait(&aq_cond, &aq_lock);
        if (!aq_run) { pthread_mutex_unlock(&aq_lock); break; }
        const unsigned avail = aq_head - aq_tail;
        const int n = avail > 1024u ? 1024 : (int)avail;
        for (int i = 0; i < n; i++) {
            const unsigned idx = (aq_tail + (unsigned)i) % AUDIO_QUEUE_FRAMES;
            in[i * 2] = aq_buf[idx * 2];
            in[i * 2 + 1] = aq_buf[idx * 2 + 1];
        }
        aq_tail += (unsigned)n;
        pthread_mutex_unlock(&aq_lock);
        audio_batch(in, (size_t)n);
    }
    return NULL;
}

static int input_fd = -1;
static int16_t pad_state[16];
static int axis_x, axis_y, axis_rx, axis_ry;   /* raw evdev values */
static int ax_min = -32768, ax_max = 32767, ay_min = -32768, ay_max = 32767;
static int arx_min = -32768, arx_max = 32767, ary_min = -32768, ary_max = 32767;

/* The bottom panel's touchscreen (Goodix on fe5e0000.i2c: /dev/input/event2 on
 * the RG DS; NEROLI_TOUCH is BANANA_TOUCH, VK_KMS_TOUCH forces a node).  The
 * core reads RETRO_DEVICE_POINTER; the bottom screen fills the bottom panel. */
static int touch_fd = -1;
static int touch_down;
static int touch_raw_x, touch_raw_y;
static int touch_min_x, touch_max_x, touch_min_y, touch_max_y;
static int16_t touch_px, touch_py;

static int has_abs(int fd, int code) {
    unsigned long bits[ABS_MAX / (8 * sizeof(long)) + 1] = {0};
    if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(bits)), bits) < 0) return 0;
    return (bits[code / (8 * sizeof(long))] >> (code % (8 * sizeof(long)))) & 1;
}

static void touch_range(int fd, int code, int *min, int *max) {
    struct input_absinfo info;
    if (ioctl(fd, EVIOCGABS(code), &info) == 0 && info.maximum > info.minimum) {
        *min = info.minimum;
        *max = info.maximum;
    }
}

static void touch_pointer_update(void) {
    const int rx = touch_max_x - touch_min_x, ry = touch_max_y - touch_min_y;
    if (rx <= 0 || ry <= 0) return;
    int x = touch_raw_x, y = touch_raw_y;
    if (x < touch_min_x) x = touch_min_x;
    if (x > touch_max_x) x = touch_max_x;
    if (y < touch_min_y) y = touch_min_y;
    if (y > touch_max_y) y = touch_max_y;
    const double nx = (double)(x - touch_min_x) / rx;
    const double ny = (double)(y - touch_min_y) / ry;
    /* the bottom screen is 320x240 at (40,240) in the core's 400x480 frame */
    const double fb_x = 40.0 + nx * 320.0;
    const double fb_y = 240.0 + ny * 240.0;
    double px = fb_x / 400.0 * 65535.0 - 32768.0;
    double py = fb_y / 480.0 * 65535.0 - 32768.0;
    if (px < -32768) px = -32768;
    if (px > 32767) px = 32767;
    if (py < -32768) py = -32768;
    if (py > 32767) py = 32767;
    touch_px = (int16_t)px;
    touch_py = (int16_t)py;
}

static void touch_open(void) {
    const char *want = getenv("VK_KMS_TOUCH");
    const char *frag = getenv("NEROLI_TOUCH");
    if (!frag || !*frag) frag = "fe5e0000";
    char node[32] = "", fallback[32] = "";
    for (int i = 0; i < 32; i++) {
        char candidate[32], sys[64], real[PATH_MAX];
        snprintf(candidate, sizeof(candidate), "/dev/input/event%d", i);
        int fd = open(candidate, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (!has_abs(fd, ABS_MT_POSITION_X)) { close(fd); continue; }
        snprintf(sys, sizeof(sys), "/sys/class/input/event%d/device", i);
        const int is_real = realpath(sys, real) != NULL;
        close(fd);
        if (want && *want) {
            if (!strcmp(want, candidate)) { snprintf(node, sizeof(node), "%s", candidate); break; }
        } else if (is_real && strstr(real, frag)) {
            snprintf(node, sizeof(node), "%s", candidate);
            break;
        }
        if (!fallback[0]) snprintf(fallback, sizeof(fallback), "%s", candidate);
    }
    if (!node[0] && want && *want) snprintf(node, sizeof(node), "%s", want);
    if (!node[0]) snprintf(node, sizeof(node), "%s", fallback);
    if (!node[0]) { fprintf(stderr, "INPUT: no touchscreen\n"); return; }
    touch_fd = open(node, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (touch_fd < 0) {
        fprintf(stderr, "INPUT: touch %s: %s\n", node, strerror(errno));
        return;
    }
    char name[64] = {0};
    ioctl(touch_fd, EVIOCGNAME(sizeof(name) - 1), name);
    touch_range(touch_fd, has_abs(touch_fd, ABS_MT_POSITION_X) ? ABS_MT_POSITION_X : ABS_X,
                &touch_min_x, &touch_max_x);
    touch_range(touch_fd, has_abs(touch_fd, ABS_MT_POSITION_Y) ? ABS_MT_POSITION_Y : ABS_Y,
                &touch_min_y, &touch_max_y);
    touch_raw_x = touch_min_x;
    touch_raw_y = touch_min_y;
    fprintf(stderr, "INPUT: touch %s (%s) x %d..%d y %d..%d\n", node, name,
            touch_min_x, touch_max_x, touch_min_y, touch_max_y);
}

static size_t audio_batch_cb(const int16_t *d, size_t f);

static void audio_cb(int16_t l, int16_t r) {
    int16_t frame[2] = { l, r };
    audio_batch_cb(frame, 1);
}

static size_t audio_batch_cb(const int16_t *d, size_t f) {
    g_audio_frames += (unsigned long)f;
    if (!audio_pcm || !aq_run || !f) return f;
    pthread_mutex_lock(&aq_lock);
    if (aq_run) {
        const unsigned used = aq_head - aq_tail;
        const unsigned space = used < AUDIO_QUEUE_FRAMES ? AUDIO_QUEUE_FRAMES - used : 0;
        const size_t n = f < space ? f : space;
        for (size_t i = 0; i < n; i++) {
            const unsigned idx = (aq_head + (unsigned)i) % AUDIO_QUEUE_FRAMES;
            aq_buf[idx * 2] = d[i * 2];
            aq_buf[idx * 2 + 1] = d[i * 2 + 1];
        }
        aq_head += (unsigned)n;
        if (n < f) g_audio_dropped += (unsigned long)(f - n);
        if (n) pthread_cond_signal(&aq_cond);
    }
    pthread_mutex_unlock(&aq_lock);
    return f;
}

static void audio_init(void) {
    audio_open((double)g_audio_rate);
    if (!audio_pcm) return;
    aq_head = aq_tail = 0;
    aq_run = 1;
    if (pthread_create(&aq_thread, NULL, audio_thread_fn, NULL) != 0) {
        fprintf(stderr, "AUDIO: no thread\n");
        aq_run = 0;
        snd_pcm_close(audio_pcm);
        audio_pcm = NULL;
    }
}

static void audio_shutdown(void) {
    if (!aq_run) return;
    pthread_mutex_lock(&aq_lock);
    aq_run = 0;
    pthread_cond_broadcast(&aq_cond);
    pthread_mutex_unlock(&aq_lock);
    pthread_join(aq_thread, NULL);
}

/* The game is paused while its menus rule the panels.  Stop feeding ALSA and
 * close it, so the held game produces no underruns while the menu or a state
 * load is busy; a loaded state then starts on a clean audio queue. */
static void audio_pause(void) {
    audio_shutdown();
    if (audio_pcm) {
        snd_pcm_drop(audio_pcm);
        snd_pcm_close(audio_pcm);
        audio_pcm = NULL;
    }
    aq_head = aq_tail = 0;
}

static void audio_resume(void) {
    if (!audio_pcm) audio_init();
}

static int16_t *input_slot(unsigned id) {
    switch (id) {
    case RETRO_DEVICE_ID_JOYPAD_B: return &pad_state[0];
    case RETRO_DEVICE_ID_JOYPAD_Y: return &pad_state[1];
    case RETRO_DEVICE_ID_JOYPAD_SELECT: return &pad_state[2];
    case RETRO_DEVICE_ID_JOYPAD_START: return &pad_state[3];
    case RETRO_DEVICE_ID_JOYPAD_UP: return &pad_state[4];
    case RETRO_DEVICE_ID_JOYPAD_DOWN: return &pad_state[5];
    case RETRO_DEVICE_ID_JOYPAD_LEFT: return &pad_state[6];
    case RETRO_DEVICE_ID_JOYPAD_RIGHT: return &pad_state[7];
    case RETRO_DEVICE_ID_JOYPAD_A: return &pad_state[8];
    case RETRO_DEVICE_ID_JOYPAD_X: return &pad_state[9];
    case RETRO_DEVICE_ID_JOYPAD_L: return &pad_state[10];
    case RETRO_DEVICE_ID_JOYPAD_R: return &pad_state[11];
    case RETRO_DEVICE_ID_JOYPAD_L2: return &pad_state[12];
    case RETRO_DEVICE_ID_JOYPAD_R2: return &pad_state[13];
    case RETRO_DEVICE_ID_JOYPAD_L3: return &pad_state[14];
    case RETRO_DEVICE_ID_JOYPAD_R3: return &pad_state[15];
    default: return NULL;
    }
}

static int16_t *evdev_slot(unsigned code) {
    switch (code) {
    case BTN_SOUTH: return input_slot(RETRO_DEVICE_ID_JOYPAD_B);
    case BTN_EAST: return input_slot(RETRO_DEVICE_ID_JOYPAD_A);
    case BTN_NORTH: return input_slot(RETRO_DEVICE_ID_JOYPAD_X);
    case BTN_WEST: return input_slot(RETRO_DEVICE_ID_JOYPAD_Y);
    case BTN_TL: return input_slot(RETRO_DEVICE_ID_JOYPAD_L);
    case BTN_TR: return input_slot(RETRO_DEVICE_ID_JOYPAD_R);
    case BTN_SELECT: return input_slot(RETRO_DEVICE_ID_JOYPAD_SELECT);
    case BTN_START: return input_slot(RETRO_DEVICE_ID_JOYPAD_START);
    case BTN_DPAD_UP: return input_slot(RETRO_DEVICE_ID_JOYPAD_UP);
    case BTN_DPAD_DOWN: return input_slot(RETRO_DEVICE_ID_JOYPAD_DOWN);
    case BTN_DPAD_LEFT: return input_slot(RETRO_DEVICE_ID_JOYPAD_LEFT);
    case BTN_DPAD_RIGHT: return input_slot(RETRO_DEVICE_ID_JOYPAD_RIGHT);
    default: return NULL;
    }
}

static int scale_axis(int value, int low, int high) {
    if (high <= low) return value;
    int64_t scaled = ((int64_t)(value - low) * 65535) / (high - low) - 32768;
    if (scaled < -32768) scaled = -32768;
    if (scaled > 32767) scaled = 32767;
    return (int)scaled;
}

static void input_range(int code, int *low, int *high) {
    struct input_absinfo info;
    if (ioctl(input_fd, EVIOCGABS(code), &info) == 0 && info.maximum > info.minimum) {
        *low = info.minimum;
        *high = info.maximum;
    }
}

static void log_axis(int code, int raw, int scaled) {
    if (getenv("VK_INPUT_LOG"))
        fprintf(stderr, "INPUT: axis %d raw=%d scaled=%d\n", code, raw, scaled);
}

static void input_init(void) {
    const char *path = getenv("VK_KMS_INPUT");
    if (!path || !*path) path = "/dev/input/event7";
    input_fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (input_fd < 0) {
        fprintf(stderr, "INPUT: open %s failed: %s\n", path, strerror(errno));
        return;
    }
    char name[64] = {0};
    if (ioctl(input_fd, EVIOCGNAME(sizeof(name) - 1), name) >= 0)
        fprintf(stderr, "INPUT: %s\n", name);
    /* The RG DS's sticks report +/-1800, not the +/-32767 libretro cores expect:
     * scale each axis by the driver's own range. */
    input_range(ABS_X, &ax_min, &ax_max);
    input_range(ABS_Y, &ay_min, &ay_max);
    input_range(ABS_RX, &arx_min, &arx_max);
    input_range(ABS_RY, &ary_min, &ary_max);
    fprintf(stderr, "INPUT: axes X %d..%d Y %d..%d RX %d..%d RY %d..%d\n",
            ax_min, ax_max, ay_min, ay_max, arx_min, arx_max, ary_min, ary_max);
    touch_open();
}

static void input_poll_cb(void) {
    struct input_event ev;
    while (input_fd >= 0 && read(input_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
        if (ev.type == EV_KEY) {
            int16_t *slot = evdev_slot(ev.code);
            if (slot) {
                *slot = ev.value ? 1 : 0;
                if (getenv("VK_INPUT_LOG"))
                    fprintf(stderr, "INPUT: code %u -> %s\n", ev.code, ev.value ? "down" : "up");
            }
            if (ev.code == BTN_MODE && ev.value) {               /* the function key (F) */
                g_open_settings = 1;
                fprintf(stderr, "QUICK: MENU\n");
            }
            /* Select+Start opens the settings (once per press, not while held) */
            static int settings_combo;
            if (pad_state[2] && pad_state[3]) {
                if (!settings_combo) { settings_combo = 1; g_open_settings = 1; fprintf(stderr, "SETTINGS: Select+Start\n"); }
            } else {
                settings_combo = 0;
            }
        } else if (ev.type == EV_ABS) {
            if (ev.code == ABS_X) { axis_x = ev.value; log_axis(ev.code, ev.value, scale_axis(ev.value, ax_min, ax_max)); }
            else if (ev.code == ABS_Y) { axis_y = ev.value; log_axis(ev.code, ev.value, scale_axis(ev.value, ay_min, ay_max)); }
            else if (ev.code == ABS_RX) { axis_rx = ev.value; log_axis(ev.code, ev.value, scale_axis(ev.value, arx_min, arx_max)); }
            else if (ev.code == ABS_RY) { axis_ry = ev.value; log_axis(ev.code, ev.value, scale_axis(ev.value, ary_min, ary_max)); }
            else if (ev.code == ABS_HAT0X) {
                int16_t *l = input_slot(RETRO_DEVICE_ID_JOYPAD_LEFT);
                int16_t *r = input_slot(RETRO_DEVICE_ID_JOYPAD_RIGHT);
                if (l && r) { *l = ev.value < 0; *r = ev.value > 0; }
            } else if (ev.code == ABS_HAT0Y) {
                int16_t *u = input_slot(RETRO_DEVICE_ID_JOYPAD_UP);
                int16_t *d = input_slot(RETRO_DEVICE_ID_JOYPAD_DOWN);
                if (u && d) { *u = ev.value < 0; *d = ev.value > 0; }
            }
        }
    }
    while (touch_fd >= 0 && read(touch_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
        if (getenv("VK_INPUT_LOG") && (ev.type == EV_KEY || ev.type == EV_ABS))
            fprintf(stderr, "TOUCH: type=%u code=%u value=%d\n", ev.type, ev.code, ev.value);
        if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
            touch_down = ev.value != 0;
            if (touch_down) touch_pointer_update();
        } else if (ev.type == EV_ABS) {
            if (ev.code == ABS_MT_POSITION_X || ev.code == ABS_X) touch_raw_x = ev.value;
            else if (ev.code == ABS_MT_POSITION_Y || ev.code == ABS_Y) touch_raw_y = ev.value;
            else if (ev.code == ABS_MT_TRACKING_ID) touch_down = ev.value >= 0;
            else continue;
            if (touch_down) touch_pointer_update();
        }
    }
}

static int16_t input_state_cb(unsigned port, unsigned device, unsigned index, unsigned id) {
    (void)port;
    if (device == RETRO_DEVICE_ANALOG) {
        if (index == RETRO_DEVICE_INDEX_ANALOG_LEFT) {
            if (id == RETRO_DEVICE_ID_ANALOG_X) return (int16_t)scale_axis(axis_x, ax_min, ax_max);
            if (id == RETRO_DEVICE_ID_ANALOG_Y) return (int16_t)scale_axis(axis_y, ay_min, ay_max);
        } else if (index == RETRO_DEVICE_INDEX_ANALOG_RIGHT) {
            if (id == RETRO_DEVICE_ID_ANALOG_X) return (int16_t)scale_axis(axis_rx, arx_min, arx_max);
            if (id == RETRO_DEVICE_ID_ANALOG_Y) return (int16_t)scale_axis(axis_ry, ary_min, ary_max);
        }
        return 0;
    }
    if (device == RETRO_DEVICE_POINTER) {
        if (id == RETRO_DEVICE_ID_POINTER_PRESSED) {
            if (getenv("VK_INPUT_LOG")) {
                static int last = -1;
                if (last != touch_down) { last = touch_down; fprintf(stderr, "POINTER: pressed=%d at %d,%d\n", touch_down, touch_px, touch_py); }
            }
            return touch_down ? 1 : 0;
        }
        if (id == RETRO_DEVICE_ID_POINTER_X) return touch_px;
        if (id == RETRO_DEVICE_ID_POINTER_Y) return touch_py;
        return 0;
    }
    if (device != RETRO_DEVICE_JOYPAD) return 0;
    int16_t *slot = input_slot(id);
    return slot ? *slot : 0;
}


/* ---- a small game picker for a start without a game ---------------------- */
#define PICK_MAX 128
static char *pick_paths[PICK_MAX];
static int pick_count;
static uint32_t *pick_pixels;
static uint32_t pick_pitch;
static uint32_t pick_w = 640, pick_h = 480;
static uint32_t pick_fb;

static int pick_cmp(const void *a, const void *b) {
    return strcasecmp(*(char *const *)a, *(char *const *)b);
}

static int pick_scan(void) {
    /* The 3DS shelf and BananaOS's own gamelist only carry cartridge images.
     * CIA files stay installable through the INSTALL CIA row and /cia. */
    static const char *exts[] = { ".3ds", ".cci", ".cxi" };
    DIR *d = opendir("/data/roms/3ds");
    pick_count = 0;
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && pick_count < PICK_MAX) {
        if (e->d_name[0] == '.') continue;
        const char *dot = strrchr(e->d_name, '.');
        if (!dot) continue;
        int wanted = 0;
        for (int i = 0; i < 3; i++)
            if (!strcasecmp(dot, exts[i])) wanted = 1;
        if (!wanted) continue;
        char path[600];
        snprintf(path, sizeof(path), "/data/roms/3ds/%s", e->d_name);
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        pick_paths[pick_count] = strdup(path);
        if (pick_paths[pick_count]) pick_count++;
    }
    closedir(d);
    qsort(pick_paths, pick_count, sizeof(pick_paths[0]), pick_cmp);
    /* A permanent install row, so there is always a CIA option even with no
     * CIA in the card's root and no games. */
    if (pick_count < PICK_MAX) {
        memmove(pick_paths + 1, pick_paths, (size_t)pick_count * sizeof(pick_paths[0]));
        pick_paths[0] = strdup("@install");
        if (pick_paths[0]) pick_count++;
    }
    return pick_count;
}

static uint32_t pick_rgb(int r, int g, int b) {
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void pick_rect(int x, int y, int w, int h, uint32_t color) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)pick_w) w = (int)pick_w - x;
    if (y + h > (int)pick_h) h = (int)pick_h - y;
    for (int r = 0; r < h; r++) {
        uint32_t *row = pick_pixels + (size_t)(y + r) * (pick_pitch / 4) + x;
        for (int c = 0; c < w; c++) row[c] = color;
    }
}

static void pick_fill(uint32_t color) {
    pick_rect(0, 0, (int)pick_w, (int)pick_h, color);
}

static void pick_text(int x, int y, int scale, uint32_t color, const char *text) {
    for (; *text; text++) {
        unsigned char ch = (unsigned char)*text;
        if (ch < 32 || ch > 126) ch = '?';
        const unsigned char *glyph = kFont8x8[ch - 32];
        for (int r = 0; r < 8; r++)
            for (int b = 0; b < 8; b++)
                if (glyph[r] & (0x80 >> b))
                    pick_rect(x + b * scale, y + r * scale, scale, scale, color);
        x += 8 * scale;
    }
}

static void pick_text_center(int y, int scale, uint32_t color, const char *text) {
    int width = (int)strlen(text) * 8 * scale;
    pick_text(((int)pick_w - width) / 2, y, scale, color, text);
}


static int utf8_next(const unsigned char *s, uint32_t *cp) {
    if (s[0] < 0x80) { *cp = s[0]; return 1; }
    if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(s[0] & 0x1F) << 6) | (s[1] & 0x3F);
        return 2;
    }
    if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(s[0] & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        return 3;
    }
    if ((s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 &&
        (s[3] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(s[0] & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) |
              ((uint32_t)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        return 4;
    }
    *cp = '?';
    return 1;
}

static const struct ui_glyph *ui_find(const struct ui_glyph *t, int n, uint32_t cp) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (t[mid].cp == cp) return &t[mid];
        if (t[mid].cp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

enum { UI_SMALL, UI_NORMAL, UI_LARGE };

static const struct ui_glyph *ui_glyph_cls(uint32_t cp, int cls) {
    const struct ui_glyph *t;
    int n;
    if (cp < 0x80) {
        t = cls == UI_SMALL ? ui_latin14 : cls == UI_LARGE ? ui_latin36 : ui_latin18;
        n = cls == UI_SMALL ? ui_latin14_n : cls == UI_LARGE ? ui_latin36_n : ui_latin18_n;
    } else {
        t = cls == UI_SMALL ? ui_cjk12 : cls == UI_LARGE ? ui_cjk36 : ui_cjk24;
        n = cls == UI_SMALL ? ui_cjk12_n : cls == UI_LARGE ? ui_cjk36_n : ui_cjk24_n;
    }
    return ui_find(t, n, cp);
}

static int ui_asc(int cls) { return cls == UI_SMALL ? ui_asc14 : cls == UI_LARGE ? ui_asc36 : ui_asc18; }

static void ui_text(int x, int y, int cls, uint32_t color, const char *text) {
    const int base = y + ui_asc(cls);
    const unsigned char *s = (const unsigned char *)text;
    int pen = x;
    while (*s) {
        uint32_t cp;
        const int n = utf8_next(s, &cp);
        if (n <= 0) break;
        const struct ui_glyph *g = ui_glyph_cls(cp, cls);
        if (!g) g = ui_glyph_cls('?', cls);
        if (g && g->w) {
            const int stride = (g->w + 7) / 8;
            for (int r = 0; r < g->h; r++) {
                const int yy = base + g->y0 + r;
                if (yy < 0 || yy >= (int)pick_h) continue;
                uint32_t *row = pick_pixels + (size_t)yy * (pick_pitch / 4);
                for (int c = 0; c < g->w; c++) {
                    if (!(ui_bits[g->off + r * stride + (c >> 3)] & (0x80 >> (c & 7)))) continue;
                    const int xx = pen + g->x0 + c;
                    if (xx >= 0 && xx < (int)pick_w) row[xx] = color;
                }
            }
        }
        if (g) pen += g->adv;
        s += n;
    }
}

static int ui_text_w(const char *text, int cls) {
    const unsigned char *s = (const unsigned char *)text;
    int w = 0;
    while (*s) {
        uint32_t cp;
        const int n = utf8_next(s, &cp);
        if (n <= 0) break;
        const struct ui_glyph *g = ui_glyph_cls(cp, cls);
        if (!g) g = ui_glyph_cls('?', cls);
        if (g) w += g->adv;
        s += n;
    }
    return w;
}

static void pick_text_utf8(int x, int y, int scale, uint32_t color, const char *text) {
    ui_text(x, y, scale >= 2 ? UI_LARGE : UI_NORMAL, color, text);
}

static int utf8_width(const char *text, int scale) {
    return ui_text_w(text, scale >= 2 ? UI_LARGE : UI_NORMAL);
}

static void pick_text_utf8_center(int y, int scale, uint32_t color, const char *text) {
    pick_text_utf8(((int)pick_w - utf8_width(text, scale)) / 2, y, scale, color, text);
}

static void t_rrect(int x0, int y0, int x1, int y1, float rad, uint32_t rgb);

static void kms_overlay_fps(int index) {
    if (index < 0 || !app_flag("app_show_fps") || g_fps < 1) return;
    for (int i = 0; i < kms_count; i++) {
        if (kms_out[i].type_id != 2) continue;   /* the top panel */
        struct kms_buf *b = &kms_panel[i].buf[index];
        if (!b->px) continue;
        char text[8];
        snprintf(text, sizeof(text), "%.1f", g_fps > 99.9 ? 99.9 : g_fps);
        /* Draw with the 36 px UI font (white on a black shadow) into the panel's
         * ABGR buffer; save the menu renderer's target. */
        uint32_t *op = pick_pixels;
        uint32_t opitch = pick_pitch, ow = pick_w, oh = pick_h, ofb = pick_fb;
        pick_pixels = (uint32_t *)b->px;
        pick_pitch = b->pitch;
        pick_w = kms_w;
        pick_h = kms_h;
        pick_fb = b->fb;
        /* A solid dark plate behind the digits: on bright game content a white
         * glyph with a shadow is still hard to read. */
        const int w = utf8_width(text, 1);
        const int bx0 = (int)kms_w - w - 20, by0 = 2;
        const int bx1 = (int)kms_w - 6, by1 = 26;
        t_rrect(bx0, by0, bx1, by1, 7.0f, 0xFF121212u);
        pick_text_utf8(bx0 + 7, by0 + 2, 1, 0xFFFFFFFFu, text);
        pick_pixels = op;
        pick_pitch = opitch;
        pick_w = ow;
        pick_h = oh;
        pick_fb = ofb;
    }
}

static void pick_text_small(int x, int y, uint32_t color, const char *text) {
    ui_text(x, y, UI_SMALL, color, text);
}

static int utf8_width_small(const char *text) { return ui_text_w(text, UI_SMALL); }

static void pick_text_small_center(int y, uint32_t color, const char *text) {
    pick_text_small(((int)pick_w - utf8_width_small(text)) / 2, y, color, text);
}

static void t_text_small(int x, int y, uint32_t c, const char *s) { pick_text_small(x, y, c, s); }

static void t_text_cx_small(int cx, int y, uint32_t c, const char *s) {
    pick_text_small(cx - utf8_width_small(s) / 2, y, c, s);
}

static void utf8_truncate(char *dst, size_t size, const char *src, int max_glyphs) {
    const unsigned char *s = (const unsigned char *)src;
    size_t used = 0;
    int glyphs = 0;
    while (*s && glyphs < max_glyphs) {
        uint32_t cp;
        const int n = utf8_next(s, &cp);
        if (n <= 0) break;
        if (used + (size_t)n + 1 > size) break;
        memcpy(dst + used, s, (size_t)n);
        used += (size_t)n;
        glyphs++;
        s += n;
    }
    dst[used] = '\0';
}

static void pick_draw(int sel, int *top) {
    const int visible = 10, line_height = 26, y0 = 96;
    if (sel < *top) *top = sel;
    if (sel >= *top + visible) *top = sel - visible + 1;
    pick_fill(pick_rgb(0x19, 0x18, 0x20));
    pick_rect(0, 0, (int)pick_w, 58, pick_rgb(0x17, 0x16, 0x1c));
    pick_text_utf8_center(10, 2, pick_rgb(0xff, 0xe6, 0x8a), "NEROLI");
    pick_text_small_center(68, pick_rgb(0xa9, 0xc3, 0xc2), Tr("Nintendo 3DS - 游戏"));
    for (int i = *top; i < *top + visible && i < pick_count; i++) {
        int y = y0 + (i - *top) * line_height;
        if (i == sel) pick_rect(16, y - 5, (int)pick_w - 32, line_height - 2,
                                pick_rgb(0xf0, 0xb4, 0x29));
        char line[96];
        if (i == 0) {
            utf8_truncate(line, sizeof(line), "INSTALL CIA...", 30);
        } else {
            const char *name = strrchr(pick_paths[i], '/');
            name = name ? name + 1 : pick_paths[i];
            utf8_truncate(line, sizeof(line), name, 30);
        }
        pick_text_utf8(28, y, 1, i == sel ? pick_rgb(0x17, 0x16, 0x1c)
                                         : pick_rgb(0xd5, 0xcf, 0xc2), line);
    }
    if (pick_count <= 1) {
        pick_text_small_center(300, pick_rgb(0xa9, 0xc3, 0xc2),
                               "Put .cia files in /data/roms/3ds/cia");
        pick_text_small_center(326, pick_rgb(0xa9, 0xc3, 0xc2),
                               "Then choose INSTALL CIA");
    }
    if (*top > 0) pick_text((int)pick_w - 26, y0, 1, pick_rgb(0x80, 0x96, 0xaa), "^");
    if (*top + visible < pick_count)
        pick_text((int)pick_w - 26, y0 + visible * line_height, 1,
                  pick_rgb(0x80, 0x96, 0xaa), "v");
    pick_text_small_center((int)pick_h - 26, pick_rgb(0xa3, 0x9d, 0x8e),
                           Tr("上下选择   A 启动   START 设置   B 返回"));
}

static void pick_dump(const char *prefix) {
    char path[256];
    snprintf(path, sizeof(path), "%s-picker.raw", prefix);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    for (uint32_t y = 0; y < pick_h; y++)
        fwrite((const char *)pick_pixels + (size_t)y * pick_pitch, pick_w * 4, 1, f);
    fclose(f);
    fprintf(stderr, "PICK: dumped %s\n", path);
}

static uint32_t ui_shown[2];
static void ui_forget(void) { ui_shown[0] = ui_shown[1] = 0; }
static void ui_mark(uint32_t fb) { ui_shown[0] = ui_shown[1] = fb; }
static void ui_mark_pair(uint32_t top_fb, uint32_t bottom_fb) {
    for (int i = 0; i < kms_count && i < 2; i++)
        ui_shown[i] = kms_out[i].type_id == 2 ? top_fb : bottom_fb;
}
static void ui_present(uint32_t top_fb, uint32_t bottom_fb) {
    for (int i = 0; i < kms_count && i < 2; i++) {
        const uint32_t fb = kms_out[i].type_id == 2 ? top_fb : bottom_fb;
        if (ui_shown[i] == fb) continue;
        drmModeSetCrtc(kms_fd, kms_out[i].crtc, fb, 0, 0, &kms_out[i].connector, 1,
                       &kms_out[i].mode);
        ui_shown[i] = fb;
    }
}

static void pick_show(void) { ui_present(pick_fb, pick_fb); }



/* ---- double-buffered UI presentation (vsync page flips, no modeset per key) */
static int ui_alloc(uint32_t **pixels, uint32_t *pitch, uint32_t *fb, uint32_t *handle, size_t *size);
static void ui_free(uint32_t fb, uint32_t handle, uint32_t *pixels, size_t size);
struct ui_buf { uint32_t *px; uint32_t pitch, fb, handle; size_t size; };
static int ui_buf_alloc(struct ui_buf *b) {
    memset(b, 0, sizeof(*b));
    return ui_alloc(&b->px, &b->pitch, &b->fb, &b->handle, &b->size);
}
static void ui_buf_free(struct ui_buf *b) {
    if (b->px) { ui_free(b->fb, b->handle, b->px, b->size); b->px = NULL; }
}
static uint32_t g_prev_top_fb, g_prev_bottom_fb;
static uint32_t g_qm_top_fb, g_qm_bottom_fb;   /* the quick menu's current pair, for the touch */
struct ui_hit { int x0, y0, x1, y1, id; };
static struct ui_hit g_hits[48];
static int g_hit_n;
static void ui_hits_reset(void) { g_hit_n = 0; }
static void ui_hit(int x0, int y0, int x1, int y1, int id) {
    if (g_hit_n < (int)(sizeof(g_hits) / sizeof(g_hits[0]))) g_hits[g_hit_n++] = (struct ui_hit){x0, y0, x1, y1, id};
}
static int ui_hit_test(int x, int y) {
    for (int i = g_hit_n - 1; i >= 0; i--)
        if (x >= g_hits[i].x0 && x < g_hits[i].x1 && y >= g_hits[i].y0 && y < g_hits[i].y1) return g_hits[i].id;
    return -1;
}
static int ui_bar_value(int x, int x0, int x1) {   /* the 0..100 value of a bar tap */
    int v = (x - x0) * 100 / (x1 - x0);
    v = (v + 2) / 5 * 5;
    return v < 0 ? 0 : v > 100 ? 100 : v;
}
static volatile int ui_flips_done;
static void ui_flip_cb(int fd, unsigned seq, unsigned sec, unsigned usec, void *data) {
    (void)fd; (void)seq; (void)sec; (void)usec; (void)data;
    ui_flips_done++;
}
static void ui_setcrtc_pair(uint32_t top_fb, uint32_t bottom_fb) {
    for (int i = 0; i < kms_count; i++) {
        const uint32_t fb = kms_out[i].type_id == 2 ? top_fb : bottom_fb;
        drmModeSetCrtc(kms_fd, kms_out[i].crtc, fb, 0, 0, &kms_out[i].connector, 1, &kms_out[i].mode);
    }
    ui_mark_pair(top_fb, bottom_fb);
}

static void ui_present_fb(uint32_t top_fb, uint32_t bottom_fb, int first) {
    if (first) {
        ui_setcrtc_pair(top_fb, bottom_fb);
        return;
    }
    ui_flips_done = 0;
    int want = 0;
    for (int i = 0; i < kms_count; i++) {
        const uint32_t fb = kms_out[i].type_id == 2 ? top_fb : bottom_fb;
        if (drmModePageFlip(kms_fd, kms_out[i].crtc, fb, DRM_MODE_PAGE_FLIP_EVENT, NULL) == 0) want++;
    }
    if (!want) {
        ui_setcrtc_pair(top_fb, bottom_fb);
        return;
    }
    struct pollfd p = { kms_fd, POLLIN, 0 };
    while (ui_flips_done < want) {
        if (poll(&p, 1, 100) <= 0) break;
        drmEventContext ev;
        memset(&ev, 0, sizeof(ev));
        ev.version = DRM_EVENT_CONTEXT_VERSION;
        ev.page_flip_handler = ui_flip_cb;
        drmHandleEvent(kms_fd, &ev);
    }
    if (ui_flips_done < want) {
        fprintf(stderr, "UI: flip timed out (%d/%d), setting the CRTC\n", ui_flips_done, want);
        ui_setcrtc_pair(top_fb, bottom_fb);
    } else {
        ui_mark_pair(top_fb, bottom_fb);
    }
}

/* ---- the in-game quick menu (R), BananaDS's menu ------------------------- */
static size_t (*core_serialize_size)(void);
static bool (*core_serialize)(void *, size_t);
static bool (*core_unserialize)(const void *, size_t);
static void (*core_reset)(void);
static int settings_screen(int in_game);
static int ui_alloc(uint32_t **pixels, uint32_t *pitch, uint32_t *fb, uint32_t *handle, size_t *size);
static void ui_free(uint32_t fb, uint32_t handle, uint32_t *pixels, size_t size);

/* the menu's palette: ROCKNIXDS Pixel's dark theme through BananaOS's (menu.c) */
#define T_BG 0x191820u
#define T_DOT 0x25232bu
#define T_PANEL 0x211f26u
#define T_BORDER 0x4a443fu
#define T_LIGHT 0xf1ede2u
#define T_GREY 0xa39d8eu
#define T_YELLOW 0xf0b429u
#define T_CYAN 0xffe68au
#define T_DARK 0x17161cu
#define T_ONSEL 0x17161cu
#define T_ONSELSUB 0x3a2e14u
#define T_RED 0xa3283au
#define T_REDL 0xff8a96u
#define T_REDDIM 0x6b2a33u
#define T_TEAL 0x1f4645u
#define T_TEALDOT 0x27524fu
#define T_TEALTXT 0xa9c3c2u
#define T_TEALLN 0x4c6a69u
#define T_LINE 0x3a3540u
#define T_PILLBG 0x2e2b33u
#define T_BODY 0xd5cfc2u
#define T_DIM 0x6b6559u
#define T_EMPTY0 0x1a191fu
#define T_EMPTY1 0x24222au
#define T_NOPIC 0x38333bu

static const char *const IC_PLAY[12] = { "............", "...#........", "...##.......", "...###......", "...####.....", "...#####....",
    "...######...", "...#####....", "...####.....", "...###......", "...##.......", "...#........" };
static const char *const IC_SAVE[12] = { "##########..", "#..#####.##.", "#..#####..##", "#..#####...#", "#..........#", "#..........#",
    "#.########.#", "#.#......#.#", "#.#......#.#", "#.#......#.#", "#.########.#", "############" };
static const char *const IC_LOAD[12] = { "............", ".####.......", "#....#......", "#.....######", "#..........#", "#....##....#",
    "#....##....#", "#..######..#", "#...####...#", "#....##....#", "#..........#", "############" };
static const char *const IC_SLIDERS[12] = { "............", "..##........", "############", "..##........", "............", "........##..",
    "############", "........##..", "............", ".....##.....", "############", ".....##....." };
static const char *const IC_RESTART[12] = { "............", "....####.#..", "...#....##..", "..#....###..", ".#..........", ".#..........",
    ".#..........", ".#........#.", "..#......#..", "...#....#...", "....####....", "............" };
static const char *const IC_EXIT[12] = { "######......", "#....#......", "#....#...#..", "#....#...##.", "#....#######", "#....#######",
    "#....#...##.", "#....#...#..", "#....#......", "#....#......", "######......", "............" };
static const char *const IC_VOL[12] = { "............", ".....#......", "....##...#..", "...###....#.", "####.#..#..#", "#..#.#...#.#",
    "#..#.#...#.#", "####.#..#..#", "...###....#.", "....##...#..", ".....#......", "............" };
static const char *const IC_SUN[12] = { ".....##.....", ".#...##...#.", "..#......#..", "....####....", "...######...", "##.######.##",
    "##.######.##", "...######...", "....####....", "..#......#..", ".#...##...#.", ".....##....." };

static void t_rect(int x, int y, int w, int h, uint32_t c) { pick_rect(x, y, w, h, c); }

static void t_bitmap(const char *const *rows, int n, int x, int y, int s, uint32_t c) {
    for (int r = 0; r < n; r++)
        for (int col = 0; rows[r][col]; col++)
            if (rows[r][col] == '#') t_rect(x + col * s, y + r * s, s, s, c);
}

static void t_icon(int kind, int x, int y, int s, uint32_t c) {
    static const char *const *const icons[] = {IC_PLAY, IC_SAVE, IC_LOAD, IC_SLIDERS, IC_RESTART, IC_EXIT};
    t_bitmap(icons[kind], 12, x, y, s, c);
}

static void t_dots(int x0, int y0, int x1, int y1, uint32_t bg, uint32_t dot) {
    t_rect(x0, y0, x1 - x0, y1 - y0, bg);
    for (int y = y0 + 3; y < y1; y += 6)
        for (int x = x0 + 3; x < x1; x += 6) t_rect(x, y, 1, 1, dot);
}

static void t_blend(int x, int y, uint32_t rgb, float a) {
    if (a <= 0) return;
    if (x < 0 || y < 0 || x >= (int)pick_w || y >= (int)pick_h) return;
    if (a > 1) a = 1;
    uint32_t *p = pick_pixels + (size_t)y * (pick_pitch / 4) + x;
    const uint32_t d = *p;
    const int r = (int)(((d >> 16) & 255) * (1 - a) + ((rgb >> 16) & 255) * a);
    const int g = (int)(((d >> 8) & 255) * (1 - a) + ((rgb >> 8) & 255) * a);
    const int b = (int)((d & 255) * (1 - a) + (rgb & 255) * a);
    *p = (uint32_t)((r << 16) | (g << 8) | b);
}

static float t_cov(float px, float py, float x0, float y0, float x1, float y1, float rad) {
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    const float hx = (x1 - x0) * 0.5f - rad, hy = (y1 - y0) * 0.5f - rad;
    const float dx = fabsf(px - cx) - hx, dy = fabsf(py - cy) - hy;
    const float ox = dx > 0 ? dx : 0, oy = dy > 0 ? dy : 0;
    const float dd = sqrtf(ox * ox + oy * oy) + fminf(fmaxf(dx, dy), 0.0f) - rad;
    return fminf(fmaxf(0.5f - dd, 0.0f), 1.0f);
}

static void t_row_fill(int x0, int x1, int y, uint32_t c) {
    if (y < 0 || y >= (int)pick_h) return;
    if (x0 < 0) x0 = 0;
    if (x1 > (int)pick_w) x1 = (int)pick_w;
    if (x0 >= x1) return;
    uint32_t *row = pick_pixels + (size_t)y * (pick_pitch / 4);
    for (int x = x0; x < x1; x++) row[x] = c;
}

static void t_rrect(int x0, int y0, int x1, int y1, float rad, uint32_t rgb) {
    const int r = (int)ceilf(rad) + 1;
    for (int y = y0; y < y1; y++) {
        const int edge = y < y0 + r || y >= y1 - r;
        if (!edge) {
            t_row_fill(x0, x1, y, rgb);
            continue;
        }
        for (int x = x0; x < x1; x++) {
            if (x >= x0 + r && x < x1 - r) {
                t_row_fill(x, x + 1, y, rgb);
                continue;
            }
            const float cov = t_cov(x + 0.5f, y + 0.5f, (float)x0, (float)y0, (float)x1, (float)y1, rad);
            if (cov > 0) t_blend(x, y, rgb, cov);
        }
    }
}

static void t_box(int x0, int y0, int x1, int y1, uint32_t bcol, uint32_t fill) {
    t_rrect(x0, y0, x1, y1, 10.0f, bcol);
    t_rrect(x0 + 2, y0 + 2, x1 - 2, y1 - 2, 9.0f, fill);
}

static void t_dotbox(int x0, int y0, int x1, int y1, float rad, int bw, uint32_t border,
                     uint32_t bg, uint32_t dot) {
    t_rrect(x0, y0, x1, y1, rad, border);
    t_rrect(x0 + bw, y0 + bw, x1 - bw, y1 - bw, fmaxf(rad - bw, 1.0f), bg);
    const int in = bw + (int)(rad * 0.3f);
    for (int y = y0 + in + 3; y + 1 <= y1 - in; y += 6)
        for (int x = x0 + in + 3; x + 1 <= x1 - in; x += 6) t_rect(x, y, 1, 1, dot);
}

static void t_text(int x, int y, uint32_t c, const char *s) { pick_text_utf8(x, y, 1, c, s); }
static void t_text_c(int y, uint32_t c, const char *s) { pick_text_utf8_center(y, 1, c, s); }
static int t_w(const char *s) { return utf8_width(s, 1); }
static void t_text_cx(int cx, int y, uint32_t c, const char *s) {
    pick_text_utf8(cx - t_w(s) / 2, y, 1, c, s);
}

static int t_chip(int x, int y, const char *label, uint32_t bg, uint32_t fg) {
    int w = utf8_width_small(label) + 18;
    t_rrect(x, y, x + w, y + 22, 11.0f, bg);
    t_text_small(x + 9, y + 4, fg, label);
    return w;
}

static int t_pill(int x, int y, const char *key, const char *label, uint32_t bg, uint32_t fg) {
    int w = 24 + utf8_width_small(label) + 20;
    t_rrect(x, y, x + w, y + 26, 13.0f, bg);
    t_rrect(x + 4, y + 4, x + 22, y + 22, 4.0f, T_LIGHT);
    t_text_small(x + 7, y + 5, T_ONSEL, key);
    t_text_small(x + 28, y + 5, fg, label);
    return w;
}


/* ---- save slots (8, with a 256x384 picture) ------------------------------ */
#define NSLOT 8
#define PIC_W 256
#define PIC_H 384
static uint8_t *g_slot_pic[NSLOT];
static int g_slot_pic_ok[NSLOT];
static int g_front;
/* The current game's slot folder: each game has its own eight slots. */
static char g_state_dir[512];

static uint32_t hash_path(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h;
}

static int path_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

/* Move the old shared slots into the first game folder that asks for them.  They
 * can only belong to one game anyway: the old layout had one set for all. */
static void state_move_legacy(const char *base, const char *dir) {
    int moved = 0;
    static const char *const exts[] = {"state", "pic"};
    for (int n = 0; n < NSLOT; n++) {
        for (int e = 0; e < 2; e++) {
            char oldp[512], newp[512];
            snprintf(oldp, sizeof oldp, "%s/slot%d.%s", base, n + 1, exts[e]);
            snprintf(newp, sizeof newp, "%s/slot%d.%s", dir, n + 1, exts[e]);
            if (!path_exists(oldp) || path_exists(newp)) continue;
            if (rename(oldp, newp) == 0) moved++;
        }
    }
    if (moved) fprintf(stderr, "STATE: moved %d shared slot files into %s\n", moved, dir);
}

static void state_dir_init(const char *rom) {
    const char *base = getenv("NEROLI_STATES");
    if (!base || !*base) base = "states";
    mkdir(base, 0755);
    char safe[80];
    const char *name = strrchr(rom, '/');
    name = name ? name + 1 : rom;
    size_t j = 0;
    for (size_t i = 0; name[i] && j < sizeof safe - 1; i++) {
        const unsigned char c = (unsigned char)name[i];
        safe[j++] = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_'
                        ? (char)c
                        : '_';
    }
    safe[j] = '\0';
    snprintf(g_state_dir, sizeof g_state_dir, "%s/%s-%08x", base, safe, hash_path(rom));
    mkdir(g_state_dir, 0755);
    state_move_legacy(base, g_state_dir);
    fprintf(stderr, "STATE: folder %s\n", g_state_dir);
}

static void slot_path(int n, const char *ext, char *out, size_t sz) {
    const char *dir = g_state_dir;
    if (!dir[0]) {
        dir = getenv("NEROLI_STATES");
        if (!dir || !*dir) dir = "states";
    }
    snprintf(out, sz, "%s/slot%d.%s", dir, n + 1, ext);
}

static int slot_used(int n) {
    char p[512];
    slot_path(n, "state", p, sizeof p);
    struct stat st;
    return stat(p, &st) == 0 && st.st_size > 0;
}

static time_t slot_time(int n) {
    char p[512];
    slot_path(n, "state", p, sizeof p);
    struct stat st;
    return stat(p, &st) == 0 ? st.st_mtime : 0;
}

static void slot_when(int n, char *out, size_t sz) {
    const time_t t = slot_time(n);
    out[0] = '\0';
    if (!t) return;
    struct tm st, now_tm, yest_tm;
    const time_t now = time(NULL);
    localtime_r(&t, &st);
    localtime_r(&now, &now_tm);
    char hhmm[16];
    strftime(hhmm, sizeof hhmm, "%H:%M", &st);
    if (st.tm_year == now_tm.tm_year && st.tm_mon == now_tm.tm_mon &&
        st.tm_mday == now_tm.tm_mday) {
        snprintf(out, sz, Tr("今天%s"), hhmm);
        return;
    }
    const time_t yest = now - 86400;
    localtime_r(&yest, &yest_tm);
    if (st.tm_year == yest_tm.tm_year && st.tm_mon == yest_tm.tm_mon &&
        st.tm_mday == yest_tm.tm_mday) {
        snprintf(out, sz, Tr("昨天%s"), hhmm);
        return;
    }
    if (st.tm_year == now_tm.tm_year)
        strftime(out, sz, "%m-%d %H:%M", &st);
    else
        strftime(out, sz, "%Y-%m-%d %H:%M", &st);
}

static int newest_slot(void) {
    int best = -1;
    time_t bt = 0;
    for (int i = 0; i < NSLOT; i++) {
        const time_t t = slot_time(i);
        if (t > bt) { bt = t; best = i; }
    }
    return best;
}

static uint8_t *map_front_buf(struct kms_panel *p, uint32_t *pitch, size_t *size) {
    struct kms_buf *b = &p->buf[g_front];
    struct drm_mode_map_dumb map = { .handle = b->handle };
    if (drmIoctl(kms_fd, DRM_IOCTL_MODE_MAP_DUMB, &map) != 0) return NULL;
    void *m = mmap(NULL, b->size, PROT_READ, MAP_SHARED, kms_fd, map.offset);
    if (m == MAP_FAILED) return NULL;
    *pitch = b->pitch;
    *size = b->size;
    return m;
}

/* the current frame (the front buffer): top screen over the bottom one */
static void capture_pic(uint8_t *pic) {
    memset(pic, 0, PIC_W * PIC_H * 4);
    if (g_front < 0) return;
    struct kms_panel *tp = NULL, *bp = NULL;
    for (int i = 0; i < kms_count; i++) {
        if (kms_panel[i].out.type_id == 2) tp = &kms_panel[i];
        else if (kms_panel[i].out.type_id == 1) bp = &kms_panel[i];
    }
    uint32_t tpit = 0, bpit = 0;
    size_t tsz = 0, bsz = 0;
    uint8_t *t = tp ? map_front_buf(tp, &tpit, &tsz) : NULL;
    uint8_t *b = bp ? map_front_buf(bp, &bpit, &bsz) : NULL;
    for (int y = 0; y < PIC_H; y++) {
        for (int x = 0; x < PIC_W; x++) {
            uint8_t *d = pic + (y * PIC_W + x) * 4;
            const uint8_t *s = NULL;
            if (y < 154 && t) {
                const int sy = 48 + y * 384 / 154, sx = x * 640 / 256;
                s = t + (size_t)sy * tpit + sx * 4;
            } else if (y >= 192 && b) {
                const int sy = (y - 192) * 480 / 192, sx = x * 640 / 256;
                s = b + (size_t)sy * bpit + sx * 4;
            }
            if (s) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; }
            else { d[0] = 0x17; d[1] = 0x16; d[2] = 0x1c; }
            d[3] = 255;
        }
    }
    if (t) munmap(t, tsz);
    if (b) munmap(b, bsz);
}

static void draw_pic_at(int x, int y, int w, int h, const uint8_t *pic) {
    if (!pic) return;
    const int stride = (int)(pick_pitch / 4);
    for (int dy = 0; dy < h; dy++) {
        const int sy = dy * PIC_H / h;
        uint32_t *dst = pick_pixels + (size_t)(y + dy) * stride + x;
        for (int dx = 0; dx < w; dx++) {
            const int sx = dx * PIC_W / w;
            const uint8_t *p = pic + ((size_t)sy * PIC_W + sx) * 4;
            dst[dx] = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
        }
    }
}

static void load_slot_pics(void) {
    for (int i = 0; i < NSLOT; i++) {
        if (!g_slot_pic[i]) g_slot_pic[i] = malloc(PIC_W * PIC_H * 4);
        g_slot_pic_ok[i] = 0;
        if (!g_slot_pic[i]) continue;
        char p[512];
        slot_path(i, "pic", p, sizeof p);
        FILE *f = fopen(p, "rb");
        if (!f) continue;
        g_slot_pic_ok[i] = fread(g_slot_pic[i], 1, PIC_W * PIC_H * 4, f) == (size_t)PIC_W * PIC_H * 4;
        fclose(f);
    }
}

/* One write, then a rename, so a state that is being saved can never replace
 * the one before it half-done. */
static int write_file(const char *path, const void *data, size_t size) {
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    size_t off = 0;
    while (off < size) {
        const ssize_t n = write(fd, (const uint8_t *)data + off, size - off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        off += (size_t)n;
    }
    close(fd);
    if (off != size || rename(tmp, path) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

static int save_slot(int n, char *msg, size_t nmsg) {
    const double t0 = now_ms();
    const size_t size = core_serialize_size();
    const double t1 = now_ms();
    if (!size) { snprintf(msg, nmsg, Tr("核心不支持存档")); return 0; }
    void *buf = malloc(size);
    if (!buf) { snprintf(msg, nmsg, Tr("内存不足")); return 0; }
    if (!core_serialize(buf, size)) { free(buf); snprintf(msg, nmsg, Tr("保存失败")); return 0; }
    const double t2 = now_ms();
    char p[512];
    slot_path(n, "state", p, sizeof p);
    const int wrote = write_file(p, buf, size);
    free(buf);
    const double t3 = now_ms();
    if (!wrote) { snprintf(msg, nmsg, Tr("无法写入存档")); return 0; }
    if (!g_slot_pic[n]) g_slot_pic[n] = malloc(PIC_W * PIC_H * 4);
    if (g_slot_pic[n]) {
        capture_pic(g_slot_pic[n]);
        slot_path(n, "pic", p, sizeof p);
        if (write_file(p, g_slot_pic[n], PIC_W * PIC_H * 4)) {
            g_slot_pic_ok[n] = 1;
        }
    }
    const double t4 = now_ms();
    snprintf(msg, nmsg, Tr("已保存到槽位 %d（%d MB）"), n + 1, (int)(size >> 20));
    fprintf(stderr,
            "SAVE: slot %d, %zu bytes: serialize %.1f ms, copy %.1f ms, state write "
            "%.1f ms, picture %.1f ms, total %.1f ms\n",
            n + 1, size, t1 - t0, t2 - t1, t3 - t2, t4 - t3, t4 - t0);
    return 1;
}

static int load_slot(int n, char *msg, size_t nmsg) {
    const double t0 = now_ms();
    char p[512];
    slot_path(n, "state", p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) { snprintf(msg, nmsg, Tr("这个槽位是空的")); return 0; }
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *buf = malloc(size > 0 ? (size_t)size : 1);
    const size_t got = buf && size > 0 ? fread(buf, 1, (size_t)size, f) : 0;
    fclose(f);
    const double t1 = now_ms();
    if (!buf || (long)got != size) { free(buf); snprintf(msg, nmsg, Tr("读取存档失败")); return 0; }
    const int ok = core_unserialize(buf, (size_t)size);
    free(buf);
    const double t2 = now_ms();
    snprintf(msg, nmsg, ok ? Tr("已读取槽位 %d") : Tr("核心拒绝了存档"), n + 1);
    fprintf(stderr, "LOAD: slot %d, %ld bytes: read %.1f ms, unserialize %.1f ms, total %.1f ms\n",
            n + 1, size, t1 - t0, t2 - t1, t2 - t0);
    return ok;
}

/* ---- volume (ALSA Master) and brightness (the panels' backlights) -------- */
static snd_mixer_elem_t *mixer_elem(snd_mixer_t **out) {
    snd_mixer_t *m = NULL;
    if (snd_mixer_open(&m, 0) < 0) return NULL;
    if (snd_mixer_attach(m, "default") < 0 || snd_mixer_selem_register(m, NULL, NULL) < 0 ||
        snd_mixer_load(m) < 0) {
        snd_mixer_close(m);
        return NULL;
    }
    snd_mixer_selem_id_t *sid;
    snd_mixer_selem_id_alloca(&sid);
    snd_mixer_selem_id_set_index(sid, 0);
    static const char *names[] = {"Master", "Internal Speakers", "Playback", NULL};
    for (int i = 0; names[i]; i++) {
        snd_mixer_selem_id_set_name(sid, names[i]);
        snd_mixer_elem_t *e = snd_mixer_find_selem(m, sid);
        if (e) { *out = m; return e; }
    }
    snd_mixer_close(m);
    return NULL;
}

static int vol_get(void) {
    snd_mixer_t *m = NULL;
    snd_mixer_elem_t *e = mixer_elem(&m);
    if (!e) return 50;
    long min = 0, max = 0, v = 0;
    snd_mixer_selem_get_playback_volume_range(e, &min, &max);
    snd_mixer_selem_get_playback_volume(e, SND_MIXER_SCHN_FRONT_LEFT, &v);
    snd_mixer_close(m);
    return max > min ? (int)((v - min) * 100 / (max - min)) : 50;
}

static void vol_set(int pct) {
    snd_mixer_t *m = NULL;
    snd_mixer_elem_t *e = mixer_elem(&m);
    if (!e) return;
    long min = 0, max = 0;
    snd_mixer_selem_get_playback_volume_range(e, &min, &max);
    snd_mixer_selem_set_playback_volume_all(e, min + (max - min) * pct / 100);
    snd_mixer_close(m);
}

static int bri_get(void) {
    long max = 0, cur = 0;
    FILE *f = fopen("/sys/class/backlight/backlight0/max_brightness", "r");
    if (!f) return 50;
    fscanf(f, "%ld", &max);
    fclose(f);
    f = fopen("/sys/class/backlight/backlight0/brightness", "r");
    if (f) { fscanf(f, "%ld", &cur); fclose(f); }
    return max > 0 ? (int)(cur * 100 / max) : 50;
}

static void bri_set(int pct) {
    for (int i = 0; i < 2; i++) {
        char path[128];
        long max = 0;
        snprintf(path, sizeof path, "/sys/class/backlight/backlight%d/max_brightness", i);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        fscanf(f, "%ld", &max);
        fclose(f);
        snprintf(path, sizeof path, "/sys/class/backlight/backlight%d/brightness", i);
        f = fopen(path, "w");
        if (f) { fprintf(f, "%ld\n", max * pct / 100); fclose(f); }
    }
}

/* ---- the menu pages ------------------------------------------------------ */
enum { QM_MAIN, QM_SAVE, QM_LOAD, QM_SET, QM_QUIT, QM_RESTART, QM_OVERWRITE };
static int qm_page, qm_sel_main, qm_sel_slot, qm_sel_set, qm_sel_over;
static int qm_vol, qm_bri;
static char qm_title[96];
static char qm_status[96];
static uint64_t qm_t0;
static int qm_last_slot;
static int qm_loading, qm_loading_slot = -1, qm_load_request = -1;

static void qm_game_title(void) {
    const char *g = getenv("NEROLI_GAME");
    if (!g || !*g) g = "Nintendo 3DS";
    const char *base = strrchr(g, '/');
    base = base ? base + 1 : g;
    snprintf(qm_title, sizeof qm_title, "%s", base);
    char *dot = strchr(qm_title, '.');
    if (dot) *dot = '\0';
    (void)qm_t0;
}

static void qm_session(char *out, size_t n) {
    const uint64_t ms = now_ms() - qm_t0;
    snprintf(out, n, "%02d:%02d", (int)(ms / 60000), (int)((ms / 1000) % 60));
}

static void qm_top_draw(void) {
    t_dots(0, 0, (int)pick_w, (int)pick_h, T_BG, T_DOT);
    t_dotbox(24, 20, (int)pick_w - 24, (int)pick_h - 28, 16.0f, 3, T_LIGHT, T_TEAL, T_TEALDOT);
    const int L = 52;
    if (qm_page == QM_SAVE || qm_page == QM_LOAD) {
        const int n = qm_sel_slot;
        const int ph = 348, pw = ph * 2 / 3, px = L + 8, py = 64;
        t_box(px - 4, py - 4, px + pw + 4, py + ph + 4, T_LIGHT, T_DARK);
        if (g_slot_pic_ok[n]) draw_pic_at(px, py, pw, ph, g_slot_pic[n]);
        else if (slot_used(n)) t_rect(px, py, pw, ph, T_NOPIC);
        else for (int yy = py; yy < py + ph; yy += 8)
            for (int xx = px; xx < px + pw; xx += 8)
                t_rect(xx, yy, 4, 4, ((xx + yy) / 8) % 2 ? T_EMPTY0 : T_EMPTY1);
        char t[64];
        snprintf(t, sizeof t, Tr("槽位 %d"), n + 1);
        t_text(px + pw + 30, py + 6, T_LIGHT, t);
        char when[32] = "";
        if (slot_used(n)) slot_when(n, when, sizeof when);
        if (when[0]) t_text_small(px + pw + 30, py + 40, T_TEALTXT, when);
        t_rect(px + pw + 30, py + 70, (int)pick_w - 24 - (px + pw + 30) - 22, 2, T_TEALLN);
        t_text_small(px + pw + 30, py + 88, T_TEALTXT,
                     qm_page == QM_SAVE ? (slot_used(n) ? Tr("A 覆盖这个槽位") : Tr("A 保存到这里"))
                                        : (slot_used(n) ? Tr("A 读取这个槽位") : Tr("这个槽位是空的")));
        (void)when;
        return;
    }
    t_chip(L, 44, Tr("已暂停"), T_LIGHT, T_DARK);
    char title[48];
    utf8_truncate(title, sizeof title, qm_title, 13);
    pick_text_utf8(L, 84, 2, T_LIGHT, title);
    t_rect(L, 128, (int)pick_w - L - 52, 2, T_TEALLN);
    char v[48], w[48];
    qm_session(v, sizeof v);
    t_text_small(L, 146, T_LIGHT, Tr("本次游戏"));
    pick_text_utf8(L, 168, 2, T_CYAN, v);
    if (qm_last_slot >= 0) {
        snprintf(v, sizeof v, Tr("槽位 %d"), qm_last_slot + 1);
        t_text_small(L + 240, 146, T_LIGHT, Tr("最后存档"));
        pick_text_utf8(L + 240, 168, 2, T_CYAN, v);
        slot_when(qm_last_slot, w, sizeof w);
        t_text_small(L + 240, 218, T_TEALTXT, w);
    } else {
        t_text_small(L + 240, 146, T_LIGHT, Tr("最后存档"));
        t_text(L + 240, 170, T_GREY, Tr("还没有存档"));
    }
    t_text_small(L, 256, T_TEALTXT, Tr("按功能键或 Select+Start 打开这个菜单"));
}

static void qm_footer(int page) {
    const char *bl = page == QM_MAIN ? Tr("继续") : Tr("返回");
    const char *al = page == QM_MAIN ? Tr("选择") : page == QM_SAVE ? Tr("保存") : page == QM_LOAD ? Tr("读取") : Tr("打开");
    const int bw = 24 + utf8_width_small(bl) + 20;
    t_pill(20, (int)pick_h - 36, "B", bl, T_LIGHT, T_DARK);
    ui_hit(20, (int)pick_h - 36, 20 + bw, (int)pick_h - 10, 400);
    const int aw = 24 + utf8_width_small(al) + 20;
    t_pill((int)pick_w - 20 - aw, (int)pick_h - 36, "A", al, T_CYAN, T_DARK);
    ui_hit((int)pick_w - 20 - aw, (int)pick_h - 36, (int)pick_w - 20, (int)pick_h - 10, 401);
}

static void qm_bar(int x, int y, int v, int sel) {
    for (int k = 0; k < 10; k++)
        t_rect(x + k * 15, y, 11, 20, k < (v + 5) / 10 ? (sel ? T_ONSEL : T_CYAN)
                                                       : (sel ? 0xc9921f : T_LINE));
}

static void qm_level_row(int x0, int y, int x1, int rh, int sel, const char *lab, int val, int hit_id) {
    t_box(x0, y, x1, y + rh, sel ? T_LIGHT : T_LINE, sel ? T_YELLOW : T_PANEL);
    t_bitmap(strcmp(lab, Tr("音量")) == 0 ? IC_VOL : IC_SUN, 12, x0 + 16, y + (rh - 24) / 2, 2,
             sel ? T_ONSEL : T_LIGHT);
    t_text(x0 + 56, y + (rh - 18) / 2, sel ? T_ONSEL : T_LIGHT, lab);
    int bx = x1 - 110 - 146;
    ui_hit(x0, y, x1, y + rh, hit_id);
    ui_hit(bx, y, bx + 146, y + rh, hit_id + 1);
    qm_bar(bx, y + (rh - 20) / 2, val, sel);
    char v[16];
    snprintf(v, sizeof v, "%d%%", val);
    t_text(x1 - 18 - t_w(v), y + (rh - 18) / 2, sel ? T_ONSEL : T_CYAN, v);
}

static void qm_bottom_draw(void) {
    ui_hits_reset();
    t_dots(0, 0, (int)pick_w, (int)pick_h, T_BG, T_DOT);
    const int gx0 = 20, gx1 = (int)pick_w - 20;
    if (qm_page == QM_MAIN) {
        t_text_small(20, 18, T_GREY, Tr("主菜单"));
        t_rect(20, 40, gx1 - gx0, 2, T_LINE);
        const char *labels[] = {Tr("继续游戏"), Tr("保存游戏"), Tr("读取游戏"), Tr("快捷设置"), Tr("重启游戏"), Tr("退出游戏")};
        char hint[64];
        const int gap = 10, tw = (gx1 - gx0 - 2 * gap) / 3, th = 148;
        for (int i = 0; i < 6; i++) {
            const int x = gx0 + (i % 3) * (tw + gap), y = 52 + (i / 3) * (th + gap);
            const int sel = i == qm_sel_main, red = i == 5;
            t_box(x, y, x + tw, y + th, sel ? (red ? T_REDL : T_LIGHT) : (red ? T_REDDIM : T_BORDER),
                  sel ? (red ? T_RED : T_YELLOW) : T_PANEL);
            ui_hit(x, y, x + tw, y + th, 100 + i);
            const uint32_t fg = sel ? (red ? 0xffffff : T_ONSEL) : (red ? T_REDL : T_LIGHT);
            const uint32_t sub = sel ? (red ? 0xffd6dc : T_ONSELSUB) : (red ? 0xc98a92 : T_GREY);
            t_icon(i, x + (tw - 36) / 2, y + 18, 3, fg);
            t_text_cx(x + tw / 2, y + 70, fg, labels[i]);
            switch (i) {
            case 0: snprintf(hint, sizeof hint, Tr("或按 B")); break;
            case 1: snprintf(hint, sizeof hint, Tr("8 个槽位")); break;
            case 2:
                if (qm_last_slot >= 0) snprintf(hint, sizeof hint, Tr("最近: 槽位 %d"), qm_last_slot + 1);
                else snprintf(hint, sizeof hint, Tr("还没有存档"));
                break;
            case 3: snprintf(hint, sizeof hint, Tr("音量、亮度、设置")); break;
            case 4: snprintf(hint, sizeof hint, Tr("从头开始")); break;
            default: snprintf(hint, sizeof hint, Tr("回到货架")); break;
            }
            t_text_cx_small(x + tw / 2, y + 104, sub, hint);
        }
        const int by = 380;
        qm_level_row(gx0, by, gx1, 52, qm_sel_main == 6, Tr("亮度"), qm_bri, 106);
        qm_footer(QM_MAIN);
        return;
    }
    if (qm_page == QM_SAVE || qm_page == QM_LOAD) {
        char h[64];
        snprintf(h, sizeof h, Tr("%s  槽位 %d/%d"), qm_page == QM_SAVE ? Tr("保存") : Tr("读取"), qm_sel_slot + 1, NSLOT);
        t_text_small(20, 18, T_GREY, h);
        t_rect(20, 40, gx1 - gx0, 2, T_LINE);
        const int gap = 10, cw = (gx1 - gx0 - 3 * gap) / 4, ch = 165;
        for (int n = 0; n < NSLOT; n++) {
            const int x = gx0 + (n % 4) * (cw + gap), y = 52 + (n / 4) * (ch + gap);
            const int sel = n == qm_sel_slot, used = slot_used(n);
            t_box(x, y, x + cw, y + ch, sel ? T_LIGHT : used ? T_BORDER : T_LINE,
                  sel ? T_YELLOW : used ? T_PANEL : T_EMPTY0);
            ui_hit(x, y, x + cw, y + ch, 200 + n);
            t_bitmap(DIG[(n + 1) % 10], 7, x + 10, y + 8, 3,
                     sel ? T_ONSEL : used ? T_LIGHT : T_DIM);
            if (n == qm_last_slot && used) t_text_small(x + cw - 8 - utf8_width_small(Tr("最后")), y + 8, sel ? T_ONSEL : T_CYAN, Tr("最后"));
            const int tth = ch - 36 - 28, ttw = tth * 2 / 3;
            const int tx = x + (cw - ttw) / 2, ty = y + 36;
            if (used && g_slot_pic_ok[n]) draw_pic_at(tx, ty, ttw, tth, g_slot_pic[n]);
            else if (used) t_rect(tx, ty, ttw, tth, T_NOPIC);
            else for (int yy = ty; yy < ty + tth; yy += 8)
                for (int xx = tx; xx < tx + ttw; xx += 8)
                    t_rect(xx, yy, 4, 4, ((xx + yy) / 8) % 2 ? T_EMPTY0 : T_EMPTY1);
            char w[32];
            if (used) slot_when(n, w, sizeof w);
            else snprintf(w, sizeof w, Tr("空"));
            t_text_cx_small(x + cw / 2, ty + tth + 6, sel ? T_ONSEL : used ? T_BODY : T_DIM, w);
        }
        if (*qm_status) pick_text_small_center(430, T_CYAN, qm_status);
        qm_footer(qm_page);
        return;
    }
    if (qm_page == QM_SET) {
        t_text_small(20, 18, T_GREY, Tr("快捷设置"));
        t_rect(20, 40, gx1 - gx0, 2, T_LINE);
        qm_level_row(gx0, 56, gx1, 54, qm_sel_set == 0, Tr("音量"), qm_vol, 300);
        qm_level_row(gx0, 120, gx1, 54, qm_sel_set == 1, Tr("亮度"), qm_bri, 301);
        const int sel = qm_sel_set == 2;
        t_box(gx0, 184, gx1, 238, sel ? T_LIGHT : T_LINE, sel ? T_YELLOW : T_PANEL);
        ui_hit(gx0, 184, gx1, 238, 302);
        t_text(gx0 + 16, 184 + 18, sel ? T_ONSEL : T_LIGHT, Tr("游戏设置"));
        t_text(gx0 + 16, 262, T_TEALTXT, Tr("分辨率、机型、语言、音频、输入…"));
        t_text(gx0 + 16, 290, T_GREY, Tr("有的核心选项下次进游戏才生效"));
        if (*qm_status) pick_text_small_center(330, T_CYAN, qm_status);
        qm_footer(QM_SET);
        return;
    }
    /* dialogs over the main page */
    t_text_small(20, 18, T_GREY, qm_page == QM_QUIT ? Tr("退出游戏") : qm_page == QM_RESTART ? Tr("重启游戏") : Tr("覆盖存档"));
    t_rect(20, 40, gx1 - gx0, 2, T_LINE);
    t_box(60, 90, (int)pick_w - 60, 360, T_LIGHT, T_DARK);
    const char *q = qm_page == QM_QUIT ? Tr("退出到货架？") : qm_page == QM_RESTART ? Tr("从头重启游戏？") : Tr("覆盖这个槽位？");
    t_text(84, 116, T_LIGHT, q);
    if (qm_page == QM_QUIT) t_text(84, 156, T_BODY, Tr("没有保存的进度会丢失"));
    else if (qm_page == QM_RESTART) t_text(84, 156, T_BODY, Tr("当前进度不会保存"));
    else {
        char b[96];
        snprintf(b, sizeof b, Tr("槽位 %d 的存档会被替换"), qm_sel_over + 1);
        t_text(84, 156, T_BODY, b);
    }
    const char *yes = qm_page == QM_QUIT ? Tr("退出") : qm_page == QM_RESTART ? Tr("重启") : Tr("覆盖");
    ui_hit(60, 90, 84, 360, 501);  /* the cancel side: anywhere on the card except the A pill */
    int w = 24 + t_w(yes) + 20;
    t_pill((int)pick_w - 84 - w, 300, "A", yes, qm_page == QM_QUIT ? T_REDL : T_LIGHT, T_DARK);
    ui_hit((int)pick_w - 84 - w, 300, (int)pick_w - 84, 326, 500);
    t_pill((int)pick_w - 84 - w - 12 - (24 + t_w(Tr("取消")) + 20), 300, "B", Tr("取消"), T_PILLBG, T_LIGHT);
}

/* A modal over both panels while the core reads a save.  The read itself is
 * synchronous, so the card is shown before load_slot() and stays until it
 * returns; BananaDS's reader shows the same kind of card. */
static void qm_loading_overlay(void) {
    for (int y = 0; y < (int)pick_h; y++)
        for (int x = 0; x < (int)pick_w; x++)
            t_blend(x, y, 0x000000, 0.58f);
    t_box(92, 136, (int)pick_w - 92, 344, T_LIGHT, T_DARK);
    pick_text_utf8_center(166, 2, T_LIGHT, Tr("正在读取"));
    char slot[64];
    snprintf(slot, sizeof slot, Tr("槽位 %d"), qm_loading_slot + 1);
    pick_text_utf8_center(224, 1, T_TEALTXT, slot);
    pick_text_utf8_center(260, 1, T_GREY, Tr("请稍候…"));
}

static void qm_draw(uint32_t *tpix, uint32_t tpit, uint32_t tfb, uint32_t *bpix, uint32_t bpit, uint32_t bfb) {
    pick_pixels = tpix;
    pick_pitch = tpit;
    pick_w = kms_w;
    pick_h = kms_h;
    pick_fb = tfb;
    qm_top_draw();
    pick_pixels = bpix;
    pick_pitch = bpit;
    pick_fb = bfb;
    g_qm_top_fb = tfb;
    g_qm_bottom_fb = bfb;
    qm_bottom_draw();
    if (qm_loading) {
        pick_pixels = tpix;
        pick_pitch = tpit;
        pick_fb = tfb;
        pick_w = kms_w;
        pick_h = kms_h;
        qm_loading_overlay();
        pick_pixels = bpix;
        pick_pitch = bpit;
        pick_fb = bfb;
        qm_loading_overlay();
    }
}

static void qm_dump_panel(uint32_t *px, uint32_t pitch, const char *prefix, const char *which, int page) {
    char path[256];
    snprintf(path, sizeof(path), "%s-quick-%s-%d.raw", prefix, which, page);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    for (uint32_t y = 0; y < kms_h; y++)
        fwrite((const char *)px + (size_t)y * pitch, kms_w * 4, 1, f);
    fclose(f);
}

static int qm_do_load(int n, uint32_t *tpix, uint32_t tpit, uint32_t tfb,
                      uint32_t *bpix, uint32_t bpit, uint32_t bfb) {
    qm_loading_slot = n;
    qm_loading = 1;
    qm_draw(tpix, tpit, tfb, bpix, bpit, bfb);
    ui_present_fb(tfb, bfb, 0);
    const char *dp = getenv("VK_KMS_DUMP");
    if (dp) {
        qm_dump_panel(tpix, tpit, dp, "top", 99);
        qm_dump_panel(bpix, bpit, dp, "bottom", 99);
    }
    char msg[96];
    const int ok = load_slot(n, msg, sizeof msg);
    qm_loading = 0;
    if (!ok) snprintf(qm_status, sizeof qm_status, "%s", msg);
    return ok;
}

static int qm_touch(int x, int y) {
    const int id = ui_hit_test(x, y);
    if (id < 0) return 0;
    const int gx1 = (int)pick_w - 20;
    const int bar_x = gx1 - 110 - 146;
    if (id == 400) {   /* the B pill / back */
        if (qm_page == QM_MAIN) return 1;
        qm_page = qm_page == QM_OVERWRITE ? QM_SAVE : QM_MAIN;
        return 0;
    }
    if (id >= 500) {
        if (id == 501) {
            qm_page = qm_page == QM_OVERWRITE ? QM_SAVE : QM_MAIN;
            return 0;
        }
        if (qm_page == QM_QUIT) { g_quit = 1; return 1; }
        if (qm_page == QM_RESTART) { core_reset(); return 1; }
        if (qm_page == QM_OVERWRITE) {
            save_slot(qm_sel_over, qm_status, sizeof(qm_status));
            qm_last_slot = newest_slot();
            qm_page = QM_SAVE;
        }
        return 0;
    }
    switch (qm_page) {
    case QM_MAIN:
        if (id >= 100 && id < 106) {
            qm_sel_main = id - 100;
            if (qm_sel_main == 0) return 1;
            if (qm_sel_main == 1) { qm_page = QM_SAVE; qm_sel_slot = 0; qm_status[0] = 0; }
            if (qm_sel_main == 2) { qm_page = QM_LOAD; qm_sel_slot = 0; qm_status[0] = 0; }
            if (qm_sel_main == 3) { qm_page = QM_SET; qm_sel_set = 0; qm_status[0] = 0; }
            if (qm_sel_main == 4) qm_page = QM_RESTART;
            if (qm_sel_main == 5) qm_page = QM_QUIT;
        } else if (id == 106) {
            qm_sel_main = 6;
        } else if (id == 107) {
            qm_sel_main = 6;
            qm_bri = ui_bar_value(x, bar_x, bar_x + 146);
            bri_set(qm_bri);
        }
        break;
    case QM_SAVE:
    case QM_LOAD:
        if (id >= 200 && id < 208) {
            const int n = id - 200;
            if (qm_sel_slot == n) {
                if (qm_page == QM_SAVE) {
                    if (slot_used(n)) { qm_sel_over = n; qm_page = QM_OVERWRITE; }
                    else { save_slot(n, qm_status, sizeof(qm_status)); qm_last_slot = newest_slot(); }
                } else if (slot_used(n)) {
                    qm_load_request = n;
                } else {
                    snprintf(qm_status, sizeof(qm_status), "%s", Tr("这个槽位是空的"));
                }
            } else {
                qm_sel_slot = n;
            }
        }
        break;
    case QM_SET:
        if (id == 300) qm_sel_set = 0;
        else if (id == 301) qm_sel_set = 1;
        else if (id == 302) {
            qm_sel_set = 2;
            g_prev_top_fb = g_qm_top_fb;
            g_prev_bottom_fb = g_qm_bottom_fb;
            settings_screen(0);
            qm_vol = vol_get();
            qm_bri = bri_get();
        } else if (id == 310) {
            qm_sel_set = 0;
            qm_vol = ui_bar_value(x, bar_x, bar_x + 146);
            vol_set(qm_vol);
        } else if (id == 311) {
            qm_sel_set = 1;
            qm_bri = ui_bar_value(x, bar_x, bar_x + 146);
            bri_set(qm_bri);
        }
        break;
    default:
        break;
    }
    return 0;
}

static int quick_menu(void) {
    if (kms_fd < 0 || !kms_find_outputs()) return 0;
    const char *input = getenv("VK_KMS_INPUT");
    if (!input || !*input) input = "/dev/input/event7";
    int fd = open(input, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) { fprintf(stderr, "QUICK: input %s: %s\n", input, strerror(errno)); return 0; }
    struct ui_buf tp[2], bp[2];
    int bufs_ok = 1;
    for (int k = 0; k < 2; k++) {
        if (!ui_buf_alloc(&tp[k]) || !ui_buf_alloc(&bp[k])) { bufs_ok = 0; break; }
    }
    if (!bufs_ok) {
        for (int k = 0; k < 2; k++) { ui_buf_free(&tp[k]); ui_buf_free(&bp[k]); }
        close(fd);
        return 0;
    }
    uint32_t *old_pixels = pick_pixels;
    uint32_t old_pitch = pick_pitch, old_w = pick_w, old_h = pick_h, old_fb = pick_fb;
    g_front = kms_front;
    qm_page = QM_MAIN;
    qm_sel_main = 0;
    qm_sel_slot = 0;
    qm_sel_set = 0;
    qm_status[0] = '\0';
    qm_loading = 0;
    qm_load_request = -1;
    qm_vol = vol_get();
    qm_bri = bri_get();
    load_slot_pics();
    qm_last_slot = newest_slot();
    qm_game_title();
    qm_t0 = g_app_start ? g_app_start : now_ms();
    fprintf(stderr, "QUICK: open\n");
    pause_game_presents();
    kms_wait_flips();
    audio_pause();
    int qm_dumped = -1, cur = 0;
#define QM_DUMP_PAGES() do { \
        const char *dp = getenv("VK_KMS_DUMP"); \
        if (dp && qm_dumped != qm_page) { \
            qm_dumped = qm_page; \
            qm_dump_panel(tp[cur].px, tp[cur].pitch, dp, "top", qm_page); \
            qm_dump_panel(bp[cur].px, bp[cur].pitch, dp, "bottom", qm_page); \
        } \
    } while (0)
    qm_draw(tp[cur].px, tp[cur].pitch, tp[cur].fb, bp[cur].px, bp[cur].pitch, bp[cur].fb);
    ui_present_fb(tp[cur].fb, bp[cur].fb, 1);
    QM_DUMP_PAGES();
    while (!g_quit) {
        struct pollfd pfd[2] = { { fd, POLLIN, 0 }, { touch_fd, POLLIN, 0 } };
        const int nfds = touch_fd >= 0 ? 2 : 1;
        if (poll(pfd, nfds, 200) <= 0) continue;
        if (nfds == 2 && (pfd[1].revents & POLLIN)) {
            struct input_event tev;
            int tapped = 0;
            while (read(touch_fd, &tev, sizeof(tev)) == (ssize_t)sizeof(tev)) {
                if (tev.type == EV_ABS) {
                    if (tev.code == ABS_MT_POSITION_X || tev.code == ABS_X) touch_raw_x = tev.value;
                    else if (tev.code == ABS_MT_POSITION_Y || tev.code == ABS_Y) touch_raw_y = tev.value;
                } else if (tev.type == EV_KEY && tev.code == BTN_TOUCH && tev.value) {
                    tapped = 1;
                }
            }
            if (tapped) {
                if (qm_touch(touch_raw_x, touch_raw_y)) goto done;
                if (qm_load_request >= 0) {
                    const int n = qm_load_request;
                    qm_load_request = -1;
                    if (qm_do_load(n, tp[cur].px, tp[cur].pitch, tp[cur].fb,
                                   bp[cur].px, bp[cur].pitch, bp[cur].fb))
                        goto done;
                }
                cur ^= 1;
                qm_draw(tp[cur].px, tp[cur].pitch, tp[cur].fb, bp[cur].px, bp[cur].pitch, bp[cur].fb);
                ui_present_fb(tp[cur].fb, bp[cur].fb, 0);
                QM_DUMP_PAGES();
                continue;
            }
        }
        if (!(pfd[0].revents & POLLIN)) continue;
        struct input_event ev;
        while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
            int action = 0;
            if (ev.type == EV_KEY && ev.value == 1) {
                if (ev.code == BTN_DPAD_UP) action = -1;
                else if (ev.code == BTN_DPAD_DOWN) action = 1;
                else if (ev.code == BTN_DPAD_LEFT) action = -2;
                else if (ev.code == BTN_DPAD_RIGHT) action = 2;
                else if (ev.code == BTN_EAST) action = 3;
                else if (ev.code == BTN_SOUTH || ev.code == BTN_START) {
                    if (qm_page == QM_MAIN) goto done;
                    if (qm_page == QM_QUIT || qm_page == QM_RESTART || qm_page == QM_OVERWRITE) {
                        qm_page = qm_page == QM_OVERWRITE ? QM_SAVE : QM_MAIN;
                    } else {
                        qm_page = QM_MAIN;
                    }
                } else if (ev.code == BTN_MODE) {
                    goto done;
                }
            } else if (ev.type == EV_ABS && ev.code == ABS_HAT0Y) {
                if (ev.value < 0) action = -1;
                else if (ev.value > 0) action = 1;
            }
            if (!action) continue;
            if (qm_page == QM_MAIN) {
                if (action == -1) qm_sel_main = qm_sel_main == 6 ? 3 : qm_sel_main < 3 ? qm_sel_main : qm_sel_main - 3;
                else if (action == 1) qm_sel_main = qm_sel_main == 6 ? 0 : qm_sel_main < 3 ? qm_sel_main + 3 : 6;
                else if (action == -2 && qm_sel_main < 6 && qm_sel_main % 3 > 0) qm_sel_main--;
                else if (action == 2 && qm_sel_main < 6 && qm_sel_main % 3 < 2) qm_sel_main++;
                else if (action == -2) { if (qm_sel_main == 6) { qm_bri = qm_bri > 0 ? qm_bri - 5 : 0; bri_set(qm_bri); } }
                else if (action == 2) { if (qm_sel_main == 6) { qm_bri = qm_bri < 100 ? qm_bri + 5 : 100; bri_set(qm_bri); } }
                else if (action == 3) {
                    if (qm_sel_main == 0) goto done;
                    if (qm_sel_main == 1) { qm_page = QM_SAVE; qm_sel_slot = 0; qm_status[0] = '\0'; }
                    if (qm_sel_main == 2) { qm_page = QM_LOAD; qm_sel_slot = 0; qm_status[0] = '\0'; }
                    if (qm_sel_main == 3) { qm_page = QM_SET; qm_sel_set = 0; qm_status[0] = '\0'; }
                    if (qm_sel_main == 4) qm_page = QM_RESTART;
                    if (qm_sel_main == 5) qm_page = QM_QUIT;
                }
            } else if (qm_page == QM_SAVE || qm_page == QM_LOAD) {
                if (action == -1 || action == 1) {
                    if (qm_sel_slot < 4 && action == 1) qm_sel_slot += 4;
                    else if (qm_sel_slot >= 4 && action == -1) qm_sel_slot -= 4;
                } else if (action == -2 || action == 2) {
                    if (action == -2 && qm_sel_slot % 4 > 0) qm_sel_slot--;
                    if (action == 2 && qm_sel_slot % 4 < 3) qm_sel_slot++;
                } else if (action == 3) {
                    if (qm_page == QM_SAVE) {
                        if (slot_used(qm_sel_slot)) { qm_sel_over = qm_sel_slot; qm_page = QM_OVERWRITE; }
                        else { save_slot(qm_sel_slot, qm_status, sizeof qm_status); qm_last_slot = newest_slot(); }
                    } else if (slot_used(qm_sel_slot)) {
                        qm_load_request = qm_sel_slot;
                    } else {
                        snprintf(qm_status, sizeof qm_status, "%s", Tr("这个槽位是空的"));
                    }
                }
            } else if (qm_page == QM_OVERWRITE) {
                if (action == 3) {
                    save_slot(qm_sel_over, qm_status, sizeof qm_status);
                    qm_last_slot = newest_slot();
                    qm_page = QM_SAVE;
                }
            } else if (qm_page == QM_SET) {
                if (action == -1) qm_sel_set = (qm_sel_set + 2) % 3;
                else if (action == 1) qm_sel_set = (qm_sel_set + 1) % 3;
                else if (action == -2) {
                    if (qm_sel_set == 0) { qm_vol = qm_vol > 0 ? qm_vol - 5 : 0; vol_set(qm_vol); }
                    if (qm_sel_set == 1) { qm_bri = qm_bri > 0 ? qm_bri - 5 : 0; bri_set(qm_bri); }
                } else if (action == 2) {
                    if (qm_sel_set == 0) { qm_vol = qm_vol < 100 ? qm_vol + 5 : 100; vol_set(qm_vol); }
                    if (qm_sel_set == 1) { qm_bri = qm_bri < 100 ? qm_bri + 5 : 100; bri_set(qm_bri); }
                } else if (action == 3 && qm_sel_set == 2) {
                    g_prev_top_fb = tp[cur].fb;
                    g_prev_bottom_fb = bp[cur].fb;
                    settings_screen(0);
                    qm_vol = vol_get();
                    qm_bri = bri_get();
                }
            } else if (qm_page == QM_QUIT && action == 3) {
                g_quit = 1;
                goto done;
            } else if (qm_page == QM_RESTART && action == 3) {
                core_reset();
                goto done;
            }
            if (qm_load_request >= 0) {
                const int n = qm_load_request;
                qm_load_request = -1;
                if (qm_do_load(n, tp[cur].px, tp[cur].pitch, tp[cur].fb,
                               bp[cur].px, bp[cur].pitch, bp[cur].fb))
                    goto done;
            }
            cur ^= 1;
            qm_draw(tp[cur].px, tp[cur].pitch, tp[cur].fb, bp[cur].px, bp[cur].pitch, bp[cur].fb);
            ui_present_fb(tp[cur].fb, bp[cur].fb, 0);
            QM_DUMP_PAGES();
        }
    }
done:
    close(fd);
    if (kms_front >= 0) {
        kms_setcrtc(kms_front);
        ui_forget();
    }
    for (int i = 0; i < NSLOT; i++) { free(g_slot_pic[i]); g_slot_pic[i] = NULL; g_slot_pic_ok[i] = 0; }
    for (int k = 0; k < 2; k++) { ui_buf_free(&tp[k]); ui_buf_free(&bp[k]); }
    pick_pixels = old_pixels;
    pick_pitch = old_pitch;
    pick_w = old_w;
    pick_h = old_h;
    pick_fb = old_fb;
    if (!g_quit) {
        audio_resume();
        resume_game_presents();
    }
    return 1;
}

/* Returns 1 with the chosen game in out, 0 when the user backs out. */

static void settings_draw(int sel) {
    static int top;
    ui_hits_reset();
    const int row_h = 30, head_h = 24, y0 = 58, y1 = 448;
    if (sel < top) top = sel;
    for (;;) {
        int y = y0, end = top;
        for (int i = top; i < SETTING_TOTAL; i++) {
            if (i == 0 || g_settings[i].section != g_settings[i - 1].section) {
                if (y + head_h + row_h > y1 && i > top) break;
                y += head_h;
            }
            if (y + row_h > y1) break;
            y += row_h;
            end = i + 1;
        }
        if (sel < end) break;
        top++;
    }
    t_dots(0, 0, (int)pick_w, (int)pick_h, T_BG, T_DOT);
    pick_rect(0, 0, (int)pick_w, 54, T_DARK);
    pick_text_utf8_center(6, 2, T_CYAN, Tr("NEROLI 设置"));
    int y = y0, end = top;
    for (int i = top; i < SETTING_TOTAL; i++) {
        if (i == 0 || g_settings[i].section != g_settings[i - 1].section) {
            if (y + head_h + row_h > y1 && i > top) break;
            t_text_small(22, y + 6, T_TEALTXT,
                         g_zh ? g_section_zh[g_settings[i].section] : g_section_en[g_settings[i].section]);
            y += head_h;
        }
        if (y + row_h > y1) break;
        ui_hit(10, y, (int)pick_w - 10, y + row_h, i);
        if (i == sel) t_rrect(10, y + 1, (int)pick_w - 10, y + row_h - 2, 8.0f, T_YELLOW);
        t_text(24, y + 3, i == sel ? T_ONSEL : T_LIGHT,
               g_zh ? g_settings[i].label_zh : g_settings[i].label_en);
        const char *name;
        if (!strcmp(g_settings[i].key, "app_gravity_cal")) {
            if (!imu_ok) name = Tr("仅游戏内");
            else name = imu_cal_valid ? Tr("已校准") : Tr("未校准");
        } else {
            name = (g_zh ? g_settings[i].names_zh : g_settings[i].names_en)[g_settings[i].value];
        }
        const int vw = utf8_width(name, 1);
        t_text((int)pick_w - 24 - vw, y + 3, i == sel ? T_ONSEL : T_TEALTXT, name);
        y += row_h;
        end = i + 1;
    }
    if (top > 0) t_text_small((int)pick_w - 24, y0 + 6, T_GREY, "^");
    if (end < SETTING_TOTAL) t_text_small((int)pick_w - 24, y1 - 14, T_GREY, "v");
    pick_text_small_center((int)pick_h - 20, T_GREY, Tr("上下选择   左右修改   B 保存退出"));
    ui_hit(0, (int)pick_h - 40, (int)pick_w, (int)pick_h, 400);
}

static void settings_dump(const char *prefix) {
    char path[256];
    snprintf(path, sizeof(path), "%s-settings.raw", prefix);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    for (uint32_t y = 0; y < pick_h; y++)
        fwrite((const char *)pick_pixels + (size_t)y * pick_pitch, pick_w * 4, 1, f);
    fclose(f);
    fprintf(stderr, "SETTINGS: dumped %s\n", path);
}

/* Show the settings on both panels and run them until B; 1 if the input device
 * cannot be opened (nothing is shown then).  in_game restores the game's last
 * frame afterwards; the picker restores its own. */

/* A 640x480 ARGB8888 dumb buffer for the menus (allocated per screen). */
static int ui_alloc(uint32_t **pixels, uint32_t *pitch, uint32_t *fb, uint32_t *handle, size_t *size) {
    if (kms_fd < 0) return 0;
    struct drm_mode_create_dumb create = { .height = kms_h, .width = kms_w, .bpp = 32 };
    if (drmIoctl(kms_fd, DRM_IOCTL_MODE_CREATE_DUMB, &create) != 0) return 0;
    const uint32_t handles[4] = { create.handle, 0, 0, 0 };
    const uint32_t pitches[4] = { create.pitch, 0, 0, 0 };
    const uint32_t offsets[4] = { 0, 0, 0, 0 };
    uint32_t f = 0;
    if (drmModeAddFB2(kms_fd, kms_w, kms_h, DRM_FORMAT_ARGB8888, handles, pitches, offsets, &f, 0) != 0) {
        struct drm_mode_destroy_dumb d = { .handle = create.handle };
        drmIoctl(kms_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &d);
        return 0;
    }
    struct drm_mode_map_dumb map = { .handle = create.handle };
    if (drmIoctl(kms_fd, DRM_IOCTL_MODE_MAP_DUMB, &map) != 0) {
        drmModeRmFB(kms_fd, f);
        struct drm_mode_destroy_dumb d = { .handle = create.handle };
        drmIoctl(kms_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &d);
        return 0;
    }
    uint32_t *p = mmap(NULL, create.size, PROT_READ | PROT_WRITE, MAP_SHARED, kms_fd, map.offset);
    if (p == MAP_FAILED) {
        drmModeRmFB(kms_fd, f);
        struct drm_mode_destroy_dumb d = { .handle = create.handle };
        drmIoctl(kms_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &d);
        return 0;
    }
    *pixels = p;
    *pitch = create.pitch;
    *fb = f;
    *handle = create.handle;
    *size = create.size;
    return 1;
}

static void ui_free(uint32_t fb, uint32_t handle, uint32_t *pixels, size_t size) {
    if (fb) drmModeRmFB(kms_fd, fb);
    if (handle) {
        struct drm_mode_destroy_dumb d = { .handle = handle };
        drmIoctl(kms_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &d);
    }
    if (pixels && pixels != MAP_FAILED) munmap(pixels, size);
}


static void gravity_calibrate_ui(int fd) {
    const uint32_t bg = pick_rgb(0x0b, 0x11, 0x18);
    const uint32_t cyan = pick_rgb(0x5e, 0xd8, 0xea);
    const uint32_t light = pick_rgb(0xd6, 0xec, 0xff);
    const uint32_t yellow = pick_rgb(0xff, 0xcf, 0x33);
    const uint32_t red = pick_rgb(0xff, 0x7a, 0x7a);

    if (!imu_ok) {
        pick_fill(bg);
        pick_text_utf8_center(80, 2, cyan, Tr("重力感应校准"));
        pick_text_utf8_center(200, 1, red, Tr("请进入游戏后校准"));
        ui_present_fb(pick_fb, pick_fb, 1);
        sleep(2);
        return;
    }

    for (int left = 5; left > 0; left--) {
        pick_fill(bg);
        pick_text_utf8_center(80, 2, cyan, Tr("重力感应校准"));
        pick_text_utf8_center(180, 1, light, Tr("请将主机水平放置，屏幕朝上"));
        char msg[96];
        snprintf(msg, sizeof msg, Tr("保持不动，%d 秒后采样..."), left);
        pick_text_utf8_center(240, 1, yellow, msg);
        ui_present_fb(pick_fb, pick_fb, 1);
        sleep(1);
    }

    pick_fill(bg);
    pick_text_utf8_center(80, 2, cyan, Tr("重力感应校准"));
    pick_text_utf8_center(240, 1, yellow, Tr("采样中..."));
    ui_present_fb(pick_fb, pick_fb, 1);

    float sum[3] = {0.0f, 0.0f, 0.0f};
    float sumsq[3] = {0.0f, 0.0f, 0.0f};
    int n = 0;
    for (int i = 0; i < 200; i++) {
        float v[3];
        if (imu_sample_raw(v)) {
            for (int k = 0; k < 3; k++) {
                sum[k] += v[k];
                sumsq[k] += v[k] * v[k];
            }
            n++;
        }
        usleep(10000);
    }

    const char *result = Tr("校准完成");
    uint32_t colour = cyan;
    if (n < 20) {
        result = Tr("请重试");
        colour = red;
    } else {
        float mean[3], var = 0.0f;
        for (int k = 0; k < 3; k++) {
            mean[k] = sum[k] / (float)n;
            float v = sumsq[k] / (float)n - mean[k] * mean[k];
            if (v > var) var = v;
        }
        float m[9], sc = 1.0f;
        if (var > 0.05f) {
            result = Tr("检测到移动，请重试");
            colour = red;
        } else if (imu_make_level(mean, m, &sc) != 0) {
            result = Tr("校准失败");
            colour = red;
        } else {
            pthread_mutex_lock(&imu_lock);
            memcpy(imu_cal, m, sizeof imu_cal);
            imu_cal_scale = sc;
            pthread_mutex_unlock(&imu_lock);
            if (imu_cal_save() != 0) {
                result = Tr("校准失败");
                colour = red;
            }
        }
    }

    pick_fill(bg);
    pick_text_utf8_center(80, 2, cyan, Tr("重力感应校准"));
    pick_text_utf8_center(220, 1, colour, result);
    ui_present_fb(pick_fb, pick_fb, 1);
    sleep(2);

    /* Keys pressed while the console is being laid down must not leak into
     * the settings list afterwards. */
    struct input_event ev;
    while (read(fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {}
}


static void motion_circle(int cx, int cy, int r, uint32_t colour) {
    if (r <= 0) return;
    for (int y = -r; y <= r; y++) {
        int w = (int)sqrtf((float)(r * r - y * y));
        pick_rect(cx - w, cy + y, 2 * w + 1, 1, colour);
    }
}

static void motion_text_center(int cx, int y, uint32_t colour, const char *text) {
    pick_text_utf8(cx - utf8_width(text, 1) / 2, y, 1, colour, text);
}

static void motion_pad(int cx, int cy, int r, float x, float y, uint32_t dot_colour) {
    const uint32_t pad_bg = pick_rgb(0x10, 0x1b, 0x25);
    const uint32_t border = pick_rgb(0x3c, 0x63, 0x78);
    const uint32_t grid = pick_rgb(0x27, 0x43, 0x54);
    const uint32_t light = pick_rgb(0xd6, 0xec, 0xff);
    motion_circle(cx, cy, r, border);
    motion_circle(cx, cy, r - 3, pad_bg);
    pick_rect(cx - r + 6, cy, 2 * r - 11, 1, grid);
    pick_rect(cx, cy - r + 6, 1, 2 * r - 11, grid);
    motion_circle(cx, cy, 2, grid);
    if (x < -1.0f) x = -1.0f;
    if (x > 1.0f) x = 1.0f;
    if (y < -1.0f) y = -1.0f;
    if (y > 1.0f) y = 1.0f;
    const float lim = (float)(r - 12);
    const int px = cx + (int)(x * lim);
    const int py = cy - (int)(y * lim);
    motion_circle(px, py, 9, border);
    motion_circle(px, py, 7, dot_colour);
    motion_circle(px, py, 2, light);
}

static void motion_test_ui(int fd) {
    static int dumped;
    const uint32_t bg = pick_rgb(0x0b, 0x11, 0x18);
    const uint32_t cyan = pick_rgb(0x5e, 0xd8, 0xea);
    const uint32_t light = pick_rgb(0xd6, 0xec, 0xff);
    const uint32_t yellow = pick_rgb(0xff, 0xcf, 0x33);
    const uint32_t grey = pick_rgb(0x9f, 0xb4, 0xc8);
    const float r2d = 180.0f / 3.14159265f;
    fprintf(stderr, "MOTION: test page\n");

    while (!g_quit) {
        float a[3] = {0.0f, 0.0f, 0.0f}, g[3] = {0.0f, 0.0f, 0.0f};
        const int live = imu_get_live(a, g);
        const float a3[3] = {a[0], -a[2], -a[1]};
        const float g3[3] = {-g[0], -g[2], -g[1]};
        const float gd[3] = {g[0] * r2d, g[1] * r2d, g[2] * r2d};
        const float g3d[3] = {g3[0] * r2d, g3[1] * r2d, g3[2] * r2d};

        pick_fill(bg);
        pick_text_utf8_center(10, 2, cyan, Tr("体感测试"));
        char status[192];
        snprintf(status, sizeof status, "%s: %s   %s: %s",
                 Tr("重力左右翻转"), g_gravity_invert_lr ? Tr("开") : Tr("关"),
                 Tr("重力校准"),
                 !imu_ok ? Tr("仅游戏内") : imu_cal_valid ? Tr("已校准") : Tr("未校准"));
        pick_text_utf8_center(56, 1, light, status);
        pick_text_utf8_center(82, 1, yellow, Tr("陀螺仪映射 (-X, -Z, -Y)"));

        motion_text_center(160, 108, light, Tr("重力 X/Z (3DS)"));
        motion_text_center(480, 108, light, Tr("陀螺仪 Z/X (3DS)"));
        /* The gravity pad is centered when the console lies flat.  The gyro pad
         * has yaw (Z) on the horizontal axis and pitch (X) on the vertical. */
        motion_pad(160, 212, 76, live ? a3[0] / 0.90f : 0.0f,
                   live ? a3[2] / 0.90f : 0.0f, cyan);
        motion_pad(480, 212, 76, live ? g3d[2] / 500.0f : 0.0f,
                   live ? g3d[0] / 500.0f : 0.0f, yellow);

        pick_text(252, 295, 1, grey, "X");
        pick_text(352, 295, 1, grey, "Y");
        pick_text(452, 295, 1, grey, "Z");
        const char *labels[4] = {
            Tr("加速度计 libretro"), Tr("加速度计 3DS"),
            Tr("陀螺仪 libretro"), Tr("陀螺仪 3DS")
        };
        for (int line = 0; line < 4; line++) {
            const float *v = line < 2 ? (line == 0 ? a : a3) : (line == 2 ? gd : g3d);
            const int label_y = 310 + line * 28;
            const int value_y = 314 + line * 28;
            pick_text_utf8(20, label_y, 1, light, labels[line]);
            for (int axis = 0; axis < 3; axis++) {
                char value[32];
                if (line < 2) snprintf(value, sizeof value, "%6.2f", live ? v[axis] : 0.0f);
                else snprintf(value, sizeof value, "%6.1f", live ? v[axis] : 0.0f);
                pick_text(250 + axis * 100, value_y, 2, yellow, value);
            }
        }
        pick_text_utf8_center(432, 1, grey,
                              Tr("平放时重力点居中；转动/倾斜主机观察圆点，B 返回"));
        ui_present_fb(pick_fb, pick_fb, 0);
        if (!dumped && getenv("VK_KMS_DUMP")) {
            dumped = 1;
            qm_dump_panel(pick_pixels, pick_pitch, getenv("VK_KMS_DUMP"), "motion", 0);
        }

        struct pollfd pfd = { .fd = fd, .events = POLLIN, .revents = 0 };
        if (poll(&pfd, 1, 100) > 0 && (pfd.revents & POLLIN)) {
            struct input_event ev;
            while (read(fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
                if (ev.type == EV_KEY && ev.value == 1 &&
                    (ev.code == BTN_SOUTH || ev.code == BTN_MODE || ev.code == BTN_START)) {
                    goto out;
                }
            }
        }
    }
out:
    /* Don't leave a queued button press for the settings list. */
    struct input_event ev;
    while (read(fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {}
}

static int settings_screen(int in_game) {
    if (kms_fd < 0 || !kms_find_outputs()) return 1;
    const char *input = getenv("VK_KMS_INPUT");
    if (!input || !*input) input = "/dev/input/event7";
    int fd = open(input, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "SETTINGS: input %s: %s\n", input, strerror(errno));
        return 1;
    }

    struct ui_buf sb[2];
    int bufs_ok = 1;
    for (int k = 0; k < 2; k++)
        if (!ui_buf_alloc(&sb[k])) bufs_ok = 0;
    if (!bufs_ok) {
        for (int k = 0; k < 2; k++) ui_buf_free(&sb[k]);
        fprintf(stderr, "SETTINGS: no scanout buffer\n");
        close(fd);
        return 1;
    }

    /* the picker's drawing functions work on these */
    uint32_t *old_pixels = pick_pixels;
    uint32_t old_pitch = pick_pitch, old_w = pick_w, old_h = pick_h, old_fb = pick_fb;
    int sel = 0, cur = 0;
    const int test_i = option_find("app_motion_test");
    const int cal_i = option_find("app_gravity_cal");
    const int reset_i = option_find("app_gravity_reset");
    pick_pixels = sb[0].px;
    pick_pitch = sb[0].pitch;
    pick_w = kms_w;
    pick_h = kms_h;
    pick_fb = sb[0].fb;
    settings_draw(sel);
    ui_present_fb(sb[0].fb, sb[0].fb, 1);
    if (getenv("VK_KMS_DUMP")) settings_dump(getenv("VK_KMS_DUMP"));
    while (!g_quit) {
        struct input_event ev;
        while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
            int action = 0;
            if (ev.type == EV_KEY && ev.value == 1) {
                if (ev.code == BTN_DPAD_UP) action = -1;
                else if (ev.code == BTN_DPAD_DOWN) action = 1;
                else if (ev.code == BTN_DPAD_LEFT) action = -2;
                else if (ev.code == BTN_DPAD_RIGHT) action = 2;
                else if (ev.code == BTN_EAST) action = 2;
                else if (ev.code == BTN_SOUTH || ev.code == BTN_MODE || ev.code == BTN_START)
                    action = 3;
            } else if (ev.type == EV_ABS && ev.code == ABS_HAT0Y) {
                if (ev.value < 0) action = -1;
                else if (ev.value > 0) action = 1;
            }
            if (!action) continue;
            if (action == 3) goto done;
            if (action == -1) sel = (sel + SETTING_TOTAL - 1) % SETTING_TOTAL;
            else if (action == 1) sel = (sel + 1) % SETTING_TOTAL;
            else if (action == -2) option_set(sel, g_settings[sel].value - 1);
            else if (action == 2) {
                /* A is the positive/change action in this screen.  The action
                 * rows use it to start calibration / reset instead of cycling
                 * a one-entry value. */
                if (sel == test_i || sel == cal_i || sel == reset_i) {
                    if (sel == test_i) {
                        motion_test_ui(fd);
                    } else if (sel == cal_i) {
                        gravity_calibrate_ui(fd);
                    } else {
                        imu_cal_reset();
                    }
                    settings_draw(sel);
                    ui_present_fb(sb[cur].fb, sb[cur].fb, 0);
                    continue;
                }
                option_set(sel, g_settings[sel].value + 1);
            }
            cur ^= 1;
            pick_pixels = sb[cur].px;
            pick_pitch = sb[cur].pitch;
            pick_fb = sb[cur].fb;
            settings_draw(sel);
            ui_present_fb(sb[cur].fb, sb[cur].fb, 0);
        }
    }
done:
    close(fd);
    config_save();
    if (in_game && kms_front >= 0) {
        kms_setcrtc(kms_front);
        ui_forget();
    } else if (g_prev_top_fb || g_prev_bottom_fb) {
        ui_present_fb(g_prev_top_fb, g_prev_bottom_fb, 0);
        g_prev_top_fb = g_prev_bottom_fb = 0;
    } else if (old_fb) {
        ui_present_fb(old_fb, old_fb, 0);
    }
    for (int k = 0; k < 2; k++) ui_buf_free(&sb[k]);
    pick_pixels = old_pixels;
    pick_pitch = old_pitch;
    pick_w = old_w;
    pick_h = old_h;
    pick_fb = old_fb;
    return 0;
}

static int pick_install(const char *path) {
    const char *core_path = getenv("NEROLI_CORE");
    if (!core_path) core_path = bundled_core_path();
    pick_fill(pick_rgb(0x0b, 0x11, 0x18));
    pick_text(36, 160, 2, pick_rgb(0xff, 0xcf, 0x33), "INSTALLING CIA...");
    pick_text(36, 220, 1, pick_rgb(0xd6, 0xec, 0xff), path);
    pick_show();
    void *core = core_path ? dlopen(core_path, RTLD_NOW | RTLD_LOCAL) : NULL;
    int (*install)(const char *) = NULL;
    if (core) install = (int (*)(const char *))dlsym(core, "neroli_install_cia");
    int rc = 5;
    if (install) {
        fprintf(stderr, "CIA: installing %s\n", path);
        rc = install(path);
    } else {
        fprintf(stderr, "CIA: installer missing in %s\n", core_path ? core_path : "(no core)");
    }
    pick_fill(pick_rgb(0x0b, 0x11, 0x18));
    pick_text(36, 160, 2, rc == 0 ? pick_rgb(0x5e, 0xd8, 0x6a) : pick_rgb(0xff, 0x7a, 0x7a),
              rc == 0 ? "INSTALLED" : "INSTALL FAILED");
    pick_text(36, 220, 1, pick_rgb(0xd6, 0xec, 0xff), path);
    pick_text(36, 260, 1, pick_rgb(0x9f, 0xb4, 0xc8), "Returning to the menu...");
    pick_show();
    sleep(3);
    if (core) dlclose(core);
    return rc;
}

static void pick_install_all(void) {
    DIR *d = opendir("/data/roms/3ds/cia");
    int count = 0;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            const char *dot = strrchr(e->d_name, '.');
            if (!dot || strcasecmp(dot, ".cia")) continue;
            char path[600];
            snprintf(path, sizeof(path), "/data/roms/3ds/cia/%s", e->d_name);
            struct stat st;
            if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
            pick_install(path);
            count++;
        }
        closedir(d);
    }
    if (!count) {
        pick_fill(pick_rgb(0x0b, 0x11, 0x18));
        pick_text(36, 160, 2, pick_rgb(0xff, 0xcf, 0x33), "NO CIA FOUND");
        pick_text(36, 220, 1, pick_rgb(0xd6, 0xec, 0xff),
                  "Put .cia files in /data/roms/3ds/cia");
        pick_text(36, 250, 1, pick_rgb(0xd6, 0xec, 0xff),
                  "Then choose Install CIA again");
        pick_show();
        sleep(3);
    } else {
        pick_fill(pick_rgb(0x0b, 0x11, 0x18));
        pick_text(36, 160, 2, pick_rgb(0x5e, 0xd8, 0x6a), "CIA INSTALL DONE");
        pick_show();
        sleep(2);
    }
}

static int kms_pick_game(char *out, size_t outsz) {
    if (kms_fd < 0 || !kms_find_outputs()) {
        fprintf(stderr, "PICK: no KMS output\n");
        return 0;
    }
    pick_w = kms_w;
    pick_h = kms_h;
    struct drm_mode_create_dumb create = { .height = pick_h, .width = pick_w, .bpp = 32 };
    if (drmIoctl(kms_fd, DRM_IOCTL_MODE_CREATE_DUMB, &create) != 0) {
        fprintf(stderr, "PICK: dumb buffer: %s\n", strerror(errno));
        return 0;
    }
    const uint32_t handles[4] = { create.handle, 0, 0, 0 };
    const uint32_t pitches[4] = { create.pitch, 0, 0, 0 };
    const uint32_t offsets[4] = { 0, 0, 0, 0 };
    if (drmModeAddFB2(kms_fd, pick_w, pick_h, DRM_FORMAT_ARGB8888, handles, pitches, offsets,
                      &pick_fb, 0) != 0) {
        fprintf(stderr, "PICK: AddFB2: %s\n", strerror(errno));
        return 0;
    }
    struct drm_mode_map_dumb map = { .handle = create.handle };
    if (drmIoctl(kms_fd, DRM_IOCTL_MODE_MAP_DUMB, &map) != 0) return 0;
    pick_pixels = mmap(NULL, create.size, PROT_READ | PROT_WRITE, MAP_SHARED, kms_fd, map.offset);
    if (pick_pixels == MAP_FAILED) { pick_pixels = NULL; return 0; }
    pick_pitch = create.pitch;

    pick_scan();
    const char *input = getenv("VK_KMS_INPUT");
    if (!input || !*input) input = "/dev/input/event7";
    int fd = open(input, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) fprintf(stderr, "PICK: input %s: %s\n", input, strerror(errno));

    int sel = 0, top = 0, result = 0;
    ui_forget();
    pick_draw(sel, &top);
    pick_show();
    if (getenv("VK_KMS_DUMP")) pick_dump(getenv("VK_KMS_DUMP"));
    while (fd >= 0 && !g_quit) {
        struct pollfd pfd = { fd, POLLIN, 0 };
        if (poll(&pfd, 1, 200) <= 0) continue;
        struct input_event ev;
        while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
            int action = 0;
            if (ev.type == EV_KEY && ev.value == 1) {
                if (ev.code == BTN_DPAD_UP) action = -1;
                else if (ev.code == BTN_DPAD_DOWN) action = 1;
                else if (ev.code == BTN_EAST) action = 2;
                else if (ev.code == BTN_START) action = 4;
                else if (ev.code == BTN_SOUTH || ev.code == BTN_MODE) action = 3;
            } else if (ev.type == EV_ABS && ev.code == ABS_HAT0Y) {
                if (ev.value < 0) action = -1;
                else if (ev.value > 0) action = 1;
            }
            if (!action) continue;
            if (action == 3) goto done;
            if (action == 4) {
                g_prev_top_fb = g_prev_bottom_fb = pick_fb;
                settings_screen(0);
                pick_draw(sel, &top);
                pick_show();
                continue;
            }
            if (!pick_count) continue;
            if (action == -1) { sel = (sel + pick_count - 1) % pick_count; pick_draw(sel, &top); pick_show(); }
            else if (action == 1) { sel = (sel + 1) % pick_count; pick_draw(sel, &top); pick_show(); }
            else if (action == 2) {
                if (sel == 0) {
                    pick_install_all();
                    result = 0;
                    goto done;
                }
                const char *chosen = pick_paths[sel];
                size_t n = strlen(chosen);
                if (n > 4 && !strcasecmp(chosen + n - 4, ".cia")) {
                    pick_install(chosen);
                    result = 0;
                    goto done;
                }
                snprintf(out, outsz, "%s", chosen);
                result = 1;
                goto done;
            }
        }
    }
done:
    if (fd >= 0) close(fd);
    if (pick_pixels) { munmap(pick_pixels, create.size); pick_pixels = NULL; }
    if (result) fprintf(stderr, "PICK: %s\n", out);
    return result;
}

static void quit_handler(int sig) {
    (void)sig;
    g_quit = 1;
}

static void segv_handler(int sig) {
    void *bt[64];
    int n = backtrace(bt, 64);
    char **syms = backtrace_symbols(bt, n);
    fprintf(stderr, "SIGSEGV %d, %d frames\n", sig, n);
    for (int i = 0; i < n; i++) {
        Dl_info info;
        if (dladdr(bt[i], &info) && info.dli_fname) {
            fprintf(stderr, "#%02d %s +0x%lx", i, info.dli_fname,
                    (unsigned long)((char *)bt[i] - (char *)info.dli_fbase));
            if (info.dli_sname)
                fprintf(stderr, " (%s)", info.dli_sname);
            fprintf(stderr, "\n");
        } else if (syms) {
            fprintf(stderr, "#%02d %s\n", i, syms[i]);
        }
    }
    _exit(139);
}

/* NEROLI_PIN_THREADS=1: the emulation/front-end thread on core 0, the audio
 * interrupt source on core 3.  The GPU decoder is pinned to core 1 by the core. */
static void pin_current_thread(int cpu)
{
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    (void)sched_setaffinity(0, sizeof(set), &set);
}

int main(int argc, char **argv) {
    g_app_start = now_ms();
    if (getenv("NEROLI_PIN_THREADS") && getenv("NEROLI_PIN_THREADS")[0] == '1')
        pin_current_thread(0);
    signal(SIGSEGV, segv_handler);
    signal(SIGTERM, quit_handler);
    signal(SIGINT, quit_handler);
    signal(SIGHUP, quit_handler);
    /* Before the core's Vulkan device exists: libmali would take the master. */
    config_load();
    lang_load();
    if (getenv("VK_KMS")) kms_open_master();
    static char picked[600];
    const char *rom = argc > 1 ? argv[1] : NULL;
    if (!rom && getenv("VK_KMS")) {
        if (!kms_pick_game(picked, sizeof(picked))) return 0;
        rom = picked;
    }
    if (!rom) rom = "/data/roms/3ds/mario land.dec.3ds";
    if (strlen(rom) > 4 && !strcasecmp(rom + strlen(rom) - 4, ".cia")) {
        const char *core_path = getenv("NEROLI_CORE");
        if (!core_path) core_path = bundled_core_path();
        if (!core_path) {
            fprintf(stderr, "CIA: NEROLI_CORE is not set and no bundled core is next to the frontend\n");
            return 1;
        }
        void *install_core = dlopen(core_path, RTLD_NOW | RTLD_LOCAL);
        if (!install_core) {
            fprintf(stderr, "CIA: dlopen %s: %s\n", core_path, dlerror());
            return 1;
        }
        int (*install)(const char *) =
            (int (*)(const char *))dlsym(install_core, "neroli_install_cia");
        if (!install) {
            fprintf(stderr, "CIA: core has no installer\n");
            dlclose(install_core);
            return 1;
        }
        fprintf(stderr, "CIA: installing %s\n", rom);
        int rc = install(rom);
        fprintf(stderr, "CIA: result %d\n", rc);
        dlclose(install_core);
        return rc ? 1 : 0;
    }
    state_dir_init(rom);
    const char *core_path = getenv("NEROLI_CORE");
    if (!core_path) core_path = bundled_core_path();
    if (!core_path) {
        fprintf(stderr, "core: NEROLI_CORE is not set and no bundled core is next to the frontend\n");
        return 1;
    }
    void *core = dlopen(core_path, RTLD_NOW | RTLD_LOCAL);
    if (!core) { fprintf(stderr, "dlopen %s: %s\n", core_path, dlerror()); return 1; }
#define SYM(n) do { *(void **)(&n) = dlsym(core, #n); if (!n) { fprintf(stderr, "missing %s\n", #n); return 1; } } while (0)
    void (*retro_set_environment)(retro_environment_t);
    void (*retro_set_video_refresh)(retro_video_refresh_t);
    void (*retro_set_audio_sample)(retro_audio_sample_t);
    void (*retro_set_audio_sample_batch)(retro_audio_sample_batch_t);
    void (*retro_set_input_poll)(retro_input_poll_t);
    void (*retro_set_input_state)(retro_input_state_t);
    void (*retro_init)(void);
    void (*retro_deinit)(void);
    bool (*retro_load_game)(const struct retro_game_info *);
    void (*retro_unload_game)(void);
    void (*retro_run)(void);
    void (*retro_get_system_info)(struct retro_system_info *);
    void (*retro_get_system_av_info)(struct retro_system_av_info *);
    SYM(retro_set_environment); SYM(retro_set_video_refresh); SYM(retro_set_audio_sample);
    SYM(retro_set_audio_sample_batch); SYM(retro_set_input_poll); SYM(retro_set_input_state);
    SYM(retro_init); SYM(retro_deinit); SYM(retro_load_game); SYM(retro_unload_game); SYM(retro_run);
    SYM(retro_get_system_info); SYM(retro_get_system_av_info);
    *(void **)(&core_serialize_size) = dlsym(core, "retro_serialize_size");
    *(void **)(&core_serialize) = dlsym(core, "retro_serialize");
    *(void **)(&core_unserialize) = dlsym(core, "retro_unserialize");
    *(void **)(&core_reset) = dlsym(core, "retro_reset");
    if (!core_serialize_size || !core_serialize || !core_unserialize || !core_reset) {
        fprintf(stderr, "missing save-state hooks\n");
        return 1;
    }
    retro_set_environment(env_cb);
    retro_set_video_refresh(video_cb);
    retro_set_audio_sample(audio_cb);
    retro_set_audio_sample_batch(audio_batch_cb);
    retro_set_input_poll(input_poll_cb);
    retro_set_input_state(input_state_cb);
    retro_init();
    motion_init();
    if (getenv("NEROLI_HITCHES") && atoi(getenv("NEROLI_HITCHES"))) {
        void (*set_hitches)(bool) =
            (void (*)(bool))dlsym(core, "_ZN6Common7Hitches17SetOverlayEnabledEb");
        if (set_hitches) {
            set_hitches(true);
            g_hitch_summary = (const char *(*)(void))dlsym(core, "neroli_hitch_summary");
            fprintf(stderr, "TRACE hitches enabled%s\n", g_hitch_summary ? "" : " (no summary)");
        } else {
            fprintf(stderr, "TRACE hitches: SetOverlayEnabled not found\n");
        }
    }
    struct retro_system_info si = {0};
    retro_get_system_info(&si);
    fprintf(stderr, "core: %s %s need_fullpath=%d\n", si.library_name, si.library_version, si.need_fullpath);
    struct retro_game_info gi = {0};
    gi.path = rom;
    if (!retro_load_game(&gi)) { fprintf(stderr, "retro_load_game failed\n"); return 1; }
    if (g_hw.context_reset) {
        fprintf(stderr, "context_reset...\n");
        g_hw.context_reset();
    }
    if (getenv("VK_KMS")) kms_init();
    const char* autoload = getenv("NEROLI_LOAD_STATE");
    if (autoload && *autoload) {
        char msg[128];
        const int slot = atoi(autoload);
        if (load_slot(slot, msg, sizeof msg)) {
            fprintf(stderr, "AUTOLOAD: loaded slot %d: %s\n", slot + 1, msg);
        } else {
            fprintf(stderr, "AUTOLOAD: failed slot %d: %s\n", slot + 1, msg);
        }
    }
    input_init();
    struct retro_system_av_info av = {0};
    retro_get_system_av_info(&av);
    if (av.timing.sample_rate > 0) g_audio_rate = (unsigned)av.timing.sample_rate;
    audio_init();
    g_src_w = av.geometry.base_width;
    g_src_h = av.geometry.base_height;
    fprintf(stderr, "av: %ux%u fps=%.3f rate=%.0f\n", av.geometry.base_width, av.geometry.base_height,
            av.timing.fps, av.timing.sample_rate);
    double t0 = now_ms();
    double trace_last_end = t0;
    trace_init();
    double core_ms = 0.0;
    /* No VKTEST_FRAMES: the app runs until the Menu button, Select+Start or a
     * signal; the test programs set it. */
    const char *test_frames = getenv("VKTEST_FRAMES");
    int total_frames = test_frames && *test_frames ? atoi(test_frames) : -1;
    struct timespec last, now;
    clock_gettime(CLOCK_MONOTONIC, &last);
    double max_frame = 0.0;
    int over33 = 0, over50 = 0;
    for (int i = 0; total_frames < 0 || i < total_frames; i++) {
        if (g_quit) break;
        const double run_start = now_ms();
        const double gap = run_start - trace_last_end;
        const double kms0 = g_kms_ms, wait0 = g_kms_wait_ms, blit0 = g_kms_blit_ms;
        const double tc0 = g_trace ? thread_cpu_ms() : 0.0;
        retro_run();
        const double run_end = now_ms();
        const double tcpu = g_trace ? thread_cpu_ms() - tc0 : 0.0;
        if (g_hitch_summary && g_frames > 0 && g_frames % 64 == 0) {
            const char *summary = g_hitch_summary();
            if (summary && *summary) fprintf(stderr, "HITCHSUM frames=%d\n%s\n", g_frames, summary);
        }
        if (g_trace && i > 0 && g_frames >= g_trace_from) {
            const double present = g_kms_ms - kms0;
            const double core_total = run_end - run_start;
            const double interval = run_end - trace_last_end;
            trace_add(interval, core_total, present, g_kms_wait_ms - wait0,
                      g_kms_blit_ms - blit0, core_total - present, tcpu, gap);
            if (interval > 20.0 && g_t_n < 80)
                fprintf(stderr, "TRACE SLOW frame=%d interval=%.3f core=%.3f present=%.3f "
                        "wait=%.3f blit=%.3f cpu_wall=%.3f cpu_thr=%.3f gap=%.3f\n",
                        g_frames, interval, core_total, present, g_kms_wait_ms - wait0,
                        g_kms_blit_ms - blit0, core_total - present, tcpu, gap);
        }
        trace_last_end = run_end;
        if (g_open_settings) {
            g_open_settings = 0;
            if (kms_inited && kms_front >= 0) quick_menu();
        }
        core_ms += run_end - run_start;
        clock_gettime(CLOCK_MONOTONIC, &now);
        double ft = (now.tv_sec - last.tv_sec) + (now.tv_nsec - last.tv_nsec) / 1e9;
        last = now;
        if (ft > max_frame) max_frame = ft;
        if (ft > 0.033) over33++;
        if (ft > 0.050) over50++;
    }
    pause_game_presents();
    const double dt = (now_ms() - t0) / 1000.0;
    fprintf(stderr, "frames=%d wall=%.2fs avg=%.1ffps max_frame=%.1fms over33=%d over50=%d "
            "core=%.1fms present=%.1fms\n",
            g_frames, dt, g_frames / dt, max_frame * 1000.0, over33, over50,
            g_frames ? core_ms / g_frames : 0.0,
            g_frames ? g_kms_ms / g_frames : 0.0);
    fprintf(stderr, "KMS split: wait=%.2fms blit=%.2fms other=%.2fms\n",
            g_frames ? g_kms_wait_ms / g_frames : 0.0,
            g_frames ? g_kms_blit_ms / g_frames : 0.0,
            g_frames ? (g_kms_ms - g_kms_wait_ms - g_kms_blit_ms) / g_frames : 0.0);
    fprintf(stderr, "KMS: busy=%d timeout=%d\n", kms_busy_count, kms_timeout_count);
    trace_finish();
    audio_shutdown();
    if (audio_pcm) {
        snd_pcm_drain(audio_pcm);
        snd_pcm_close(audio_pcm);
        audio_pcm = NULL;
        fprintf(stderr, "AUDIO: %lu in, %lu out (%.1f s at 48000 Hz), %lu dropped, %lu xruns, %lu stretched frames, ratio %.4f\n",
                g_audio_frames, g_audio_written, g_audio_written / 48000.0,
                g_audio_dropped, g_audio_xruns, g_audio_stretched, a_last_ratio);
    }
    if (g_hw.context_destroy) g_hw.context_destroy();
    retro_unload_game();
    retro_deinit();
    motion_shutdown();
    dlclose(core);
    if (g_config_dirty) config_save();
    return 0;
}
