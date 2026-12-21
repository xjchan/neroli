#define _GNU_SOURCE
#include "libretro.h"
#include "libretro_vulkan.h"
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <signal.h>
#include <execinfo.h>
#include <unistd.h>

static struct retro_hw_render_callback g_hw;
static const struct retro_hw_render_context_negotiation_interface_vulkan *g_neg;
static struct retro_hw_render_interface_vulkan g_iface;
static VkInstance g_instance;
static VkPhysicalDevice g_phys;
static struct retro_vulkan_context g_ctx;
static int g_frames;
static int g_vulkan;

static void log_cb(enum retro_log_level level, const char *fmt, ...) {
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

static void set_image_cb(void *handle, const struct retro_vulkan_image *image,
                         uint32_t num_semaphores, const VkSemaphore *semaphores,
                         uint32_t src_queue_family) {
    (void)handle; (void)image; (void)num_semaphores; (void)semaphores; (void)src_queue_family;
}
static uint32_t get_sync_index_cb(void *handle) { (void)handle; return 0; }
static uint32_t get_sync_index_mask_cb(void *handle) { (void)handle; return 1; }
static void wait_sync_index_cb(void *handle) { (void)handle; if (g_ctx.device) vkDeviceWaitIdle(g_ctx.device); }
static void set_command_buffers_cb(void *handle, uint32_t n, const VkCommandBuffer *cmd) { (void)handle; (void)n; (void)cmd; }
static void lock_queue_cb(void *handle) { (void)handle; }
static void unlock_queue_cb(void *handle) { (void)handle; }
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
        VK_EXT_DEVICE_ADDRESS_BINDING_REPORT_EXTENSION_NAME, NULL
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

static bool env_cb(unsigned cmd, void *data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *(const char **)data = "/data/banana/neroli/userdata/system"; return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char **)data = "/data/banana/neroli/userdata/save"; return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)data = false; return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: *(bool *)data = true; return true;
    case RETRO_ENVIRONMENT_GET_LANGUAGE: *(unsigned *)data = RETRO_LANGUAGE_ENGLISH; return true;
    case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE: *(int *)data = 3; return true;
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
        static const char *pairs[] = {
            "citra_graphics_api", "Vulkan", "citra_resolution_factor", "1",
            "citra_use_disk_shader_cache", "enabled", "citra_use_hw_shader", "enabled",
            "citra_use_shader_jit", "enabled", "citra_is_new_3ds", "New 3DS",
            "citra_render_3d", "off", "citra_factor_3d", "0", "citra_texture_filter", "none",
            "citra_layout_option", "default", "citra_large_screen_proportion", "4.00",
            "citra_swap_screen", "Top", "citra_audio_emulation", "hle",
            "citra_cpu_clock_percentage", "100", "citra_use_cpu_jit", "enabled",
            "citra_use_fastinterp", "enabled", "citra_region_value", "Auto",
            "citra_language_value", "English", "citra_input_type", "auto",
            "citra_shaders_accurate_mul", "enabled", "citra_screen_upscaling", "off",
            "citra_screen_upscaling_sharpness", "1", "citra_screen_upscaling_bottom", "off",
            "citra_texture_sampling", "GameControlled", "citra_custom_textures", "disabled",
            "citra_dump_textures", "disabled", "citra_swap_screen_mode", "Toggle",
            "citra_use_virtual_sd", "enabled", "citra_use_libretro_save_path", "LibRetro Default",
            "citra_analog_function", "c_stick_and_touchscreen", "citra_analog_deadzone", "15",
            "citra_enable_mouse_touchscreen", "enabled", "citra_enable_touch_touchscreen", "enabled",
            "citra_enable_touch_pointer_timeout", "enabled", "citra_enable_motion", "enabled",
            "citra_motion_sensitivity", "1.0", "citra_output_resolution_factor", "1",
            NULL, NULL };
        for (int i = 0; pairs[i]; i += 2) if (!strcmp(v->key, pairs[i])) { v->value = pairs[i + 1]; return true; }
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
static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch_cb(const int16_t *d, size_t f) { (void)d; return f; }
static unsigned long g_frame;
static void input_poll_cb(void) {}

static int16_t autoplay_state(unsigned id) {
    if (getenv("VK_AUTOPLAY") == NULL)
        return 0;
    /* Press A to get through the title/file/level prompts, Start occasionally. */
    unsigned phase = g_frame % 120;
    if (id == RETRO_DEVICE_ID_JOYPAD_A && phase < 4)
        return 1;
    if (id == RETRO_DEVICE_ID_JOYPAD_START && (g_frame % 600) < 4)
        return 1;
    return 0;
}

static int16_t input_state_cb(unsigned a, unsigned b, unsigned c, unsigned d) {
    (void)a; (void)c;
    if (b != RETRO_DEVICE_JOYPAD)
        return 0;
    return autoplay_state(d);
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

int main(int argc, char **argv) {
    signal(SIGSEGV, segv_handler);
    const char *rom = argc > 1 ? argv[1] : "/data/roms/3ds/mario land.dec.3ds";
    const char *core_path = getenv("NEROLI_CORE");
    if (!core_path) core_path = getenv("AZAHAR_CORE");
    if (!core_path) {
        fprintf(stderr, "set NEROLI_CORE to the core path\n");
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
    retro_set_environment(env_cb);
    retro_set_video_refresh(video_cb);
    retro_set_audio_sample(audio_cb);
    retro_set_audio_sample_batch(audio_batch_cb);
    retro_set_input_poll(input_poll_cb);
    retro_set_input_state(input_state_cb);
    retro_init();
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
    struct retro_system_av_info av = {0};
    retro_get_system_av_info(&av);
    fprintf(stderr, "av: %ux%u fps=%.3f\n", av.geometry.base_width, av.geometry.base_height, av.timing.fps);
    double t0 = (double)clock() / CLOCKS_PER_SEC;
    int total_frames = getenv("VKTEST_FRAMES") ? atoi(getenv("VKTEST_FRAMES")) : 300;
    for (int i = 0; i < total_frames; i++) {
        g_frame = (unsigned long)i;
        retro_run();
        if (g_ctx.device) vkDeviceWaitIdle(g_ctx.device);
    }
    double dt = (double)clock() / CLOCKS_PER_SEC - t0;
    fprintf(stderr, "frames=%d time=%.2fs\n", g_frames, dt);
    if (g_hw.context_destroy) g_hw.context_destroy();
    retro_unload_game();
    retro_deinit();
    dlclose(core);
    return 0;
}
