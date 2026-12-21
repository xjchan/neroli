/* Isolate the Mali ICD's dma-buf export behaviour.
 *
 * Builds a bare Vulkan device (no libretro core) and tries the combinations the
 * KMS presenter needs, printing what each step returns.  Run on the device with
 * the Mali ICD:
 *
 *   VK_ICD_FILENAMES=.../mali.json VK_DRIVER_FILES=.../mali.json ./vkexport_test
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdbool.h>

#include <vulkan/vulkan.h>

/* The bundled loader exports only the 1.0 entry points, so the 1.1 ones come
 * through the proc-addr functions. */
static PFN_vkGetMemoryFdKHR p_get_fd;
static PFN_vkGetPhysicalDeviceImageFormatProperties2 p_get_format2;

static void show_error(const char *what, VkResult r) {
    fprintf(stderr, "  %-46s = %d (%s)\n", what, r,
            r == VK_SUCCESS ? "VK_SUCCESS" : "error");
}

static bool test_export(VkPhysicalDevice phys, VkDevice dev, VkQueue queue,
                        VkFormat fmt, VkImageTiling tiling, uint64_t modifier,
                        VkExternalMemoryHandleTypeFlagBits handle_type) {
    (void)queue;
    bool drm_mod = tiling == VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    fprintf(stderr, "== format %d tiling %d modifier %llx handle %x\n",
            fmt, tiling, (unsigned long long)modifier, handle_type);

    VkPhysicalDeviceExternalImageFormatInfo efi = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
        .handleType = handle_type,
    };
    VkPhysicalDeviceImageDrmFormatModifierInfoEXT drm_info = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT,
        .drmFormatModifier = (uint32_t)modifier,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    if (drm_mod) efi.pNext = &drm_info;
    VkPhysicalDeviceImageFormatInfo2 ifi = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
        .format = fmt,
        .type = VK_IMAGE_TYPE_2D,
        .tiling = tiling,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .pNext = &efi,
    };
    VkExternalImageFormatProperties ext_props = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES,
    };
    VkImageFormatProperties2 props = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2,
        .pNext = &ext_props,
    };
    VkResult r = p_get_format2(phys, &ifi, &props);
    show_error("vkGetPhysicalDeviceImageFormatProperties2", r);
    if (r != VK_SUCCESS) return false;
    fprintf(stderr, "  external features: %x (exportable=%d)\n",
            ext_props.externalMemoryProperties.externalMemoryFeatures,
            (ext_props.externalMemoryProperties.externalMemoryFeatures &
             VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT) != 0);

    VkExternalMemoryImageCreateInfo eci = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
        .handleTypes = handle_type,
    };
    VkImageDrmFormatModifierListCreateInfoEXT mli = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT,
        .drmFormatModifierCount = 1,
        .pDrmFormatModifiers = (const uint64_t *)&modifier,
    };
    if (drm_mod) eci.pNext = &mli;
    VkImageCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = &eci,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = fmt,
        .extent = { 640, 480, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = tiling,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VkImage img = VK_NULL_HANDLE;
    r = vkCreateImage(dev, &ici, NULL, &img);
    show_error("vkCreateImage", r);
    if (r != VK_SUCCESS) return false;

    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev, img, &req);
    VkExportMemoryAllocateInfo ema = {
        .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
        .handleTypes = handle_type,
    };
    VkMemoryAllocateInfo ai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = &ema,
        .allocationSize = req.size,
    };
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    for (uint32_t m = 0; m < mp.memoryTypeCount; m++) {
        if ((req.memoryTypeBits & (1u << m)) &&
            (mp.memoryTypes[m].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
            ai.memoryTypeIndex = m;
            break;
        }
    }
    VkDeviceMemory mem = VK_NULL_HANDLE;
    r = vkAllocateMemory(dev, &ai, NULL, &mem);
    show_error("vkAllocateMemory(export)", r);
    if (r != VK_SUCCESS) { vkDestroyImage(dev, img, NULL); return false; }
    r = vkBindImageMemory(dev, img, mem, 0);
    show_error("vkBindImageMemory", r);

    int fd = -12345;
    VkMemoryGetFdInfoKHR gfi = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR,
        .memory = mem,
        .handleType = handle_type,
    };
    r = p_get_fd(dev, &gfi, &fd);
    show_error("vkGetMemoryFdKHR", r);
    fprintf(stderr, "  fd = %d\n", fd);

    /* Also try OPAQUE_FD on the same allocation. */
    VkMemoryGetFdInfoKHR gfi2 = gfi;
    gfi2.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
    int fd2 = -12345;
    VkResult r2 = p_get_fd(dev, &gfi2, &fd2);
    fprintf(stderr, "  OPAQUE_FD vkGetMemoryFdKHR = %d fd = %d\n", r2, fd2);

    if (fd >= 0) {
        VkImageSubresource sub = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0 };
        VkSubresourceLayout lay;
        memset(&lay, 0, sizeof(lay));
        vkGetImageSubresourceLayout(dev, img, &sub, &lay);
        fprintf(stderr, "  layout offset=%llu size=%llu rowPitch=%llu\n",
                (unsigned long long)lay.offset, (unsigned long long)lay.size,
                (unsigned long long)lay.rowPitch);
        close(fd);
    }
    if (fd2 >= 0) close(fd2);
    vkDestroyImage(dev, img, NULL);
    vkFreeMemory(dev, mem, NULL);
    return fd >= 0;
}

static void list_modifiers(VkPhysicalDevice phys, VkFormat fmt) {
    VkDrmFormatModifierPropertiesListEXT list = {
        .sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT,
    };
    VkFormatProperties2 props = {
        .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2,
        .pNext = &list,
    };
    vkGetPhysicalDeviceFormatProperties2(phys, fmt, &props);
    fprintf(stderr, "format %d: %u drm modifier(s)\n", fmt, list.drmFormatModifierCount);
    if (!list.drmFormatModifierCount) return;
    VkDrmFormatModifierPropertiesEXT *mods = calloc(list.drmFormatModifierCount, sizeof(*mods));
    list.pDrmFormatModifierProperties = mods;
    vkGetPhysicalDeviceFormatProperties2(phys, fmt, &props);
    for (uint32_t i = 0; i < list.drmFormatModifierCount; i++)
        fprintf(stderr, "  modifier %016llx planes=%u features=%x\n",
                (unsigned long long)mods[i].drmFormatModifier,
                mods[i].drmFormatModifierPlaneCount,
                mods[i].drmFormatModifierTilingFeatures);
    free(mods);
}

static void query_handle(VkPhysicalDevice phys, VkFormat fmt, VkImageTiling tiling,
                         uint64_t modifier, VkExternalMemoryHandleTypeFlagBits htype) {
    VkPhysicalDeviceExternalImageFormatInfo efi = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
        .handleType = htype,
    };
    VkPhysicalDeviceImageDrmFormatModifierInfoEXT drm_info = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT,
        .drmFormatModifier = (uint32_t)modifier,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    if (tiling == VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT) efi.pNext = &drm_info;
    VkPhysicalDeviceImageFormatInfo2 ifi = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
        .format = fmt,
        .type = VK_IMAGE_TYPE_2D,
        .tiling = tiling,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .pNext = &efi,
    };
    VkExternalImageFormatProperties ext_props = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES,
    };
    VkImageFormatProperties2 props = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2,
        .pNext = &ext_props,
    };
    VkResult r = p_get_format2(phys, &ifi, &props);
    fprintf(stderr, "  fmt %d tiling %d mod %llx handle %x -> %d features=%x\n",
            fmt, tiling, (unsigned long long)modifier, htype, r,
            r == VK_SUCCESS ? ext_props.externalMemoryProperties.externalMemoryFeatures : 0);
}

static void query_plain(VkPhysicalDevice phys, VkFormat fmt, VkImageTiling tiling,
                        VkImageUsageFlags usage, uint64_t modifier) {
    VkPhysicalDeviceImageDrmFormatModifierInfoEXT drm_info = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT,
        .drmFormatModifier = (uint32_t)modifier,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VkPhysicalDeviceImageFormatInfo2 ifi = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
        .format = fmt,
        .type = VK_IMAGE_TYPE_2D,
        .tiling = tiling,
        .usage = usage,
    };
    if (tiling == VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT) ifi.pNext = &drm_info;
    VkImageFormatProperties2 props = { .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2 };
    VkResult r = p_get_format2(phys, &ifi, &props);
    fprintf(stderr, "  plain fmt %d tiling %d usage %x mod %llx -> %d\n", fmt, tiling, usage,
            (unsigned long long)modifier, r);
}

int main(void) {
    VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "vkexport_test",
        .apiVersion = VK_API_VERSION_1_1,
    };
    VkInstanceCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
    };
    VkInstance inst;
    if (vkCreateInstance(&ci, NULL, &inst) != VK_SUCCESS) {
        fprintf(stderr, "vkCreateInstance failed\n");
        return 1;
    }
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(inst, &n, NULL);
    if (!n) { fprintf(stderr, "no device\n"); return 1; }
    VkPhysicalDevice *phys = calloc(n, sizeof(*phys));
    vkEnumeratePhysicalDevices(inst, &n, phys);
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(phys[0], &p);
    fprintf(stderr, "device: %s driver %u.%u.%u api %u.%u.%u\n", p.deviceName,
            VK_API_VERSION_MAJOR(p.driverVersion), VK_API_VERSION_MINOR(p.driverVersion),
            VK_API_VERSION_PATCH(p.driverVersion), VK_API_VERSION_MAJOR(p.apiVersion),
            VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion));

    uint32_t ecount = 0;
    vkEnumerateDeviceExtensionProperties(phys[0], NULL, &ecount, NULL);
    VkExtensionProperties *exts = calloc(ecount, sizeof(*exts));
    vkEnumerateDeviceExtensionProperties(phys[0], NULL, &ecount, exts);
    const char *want[] = {
        VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME, VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
        VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
        VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME, NULL };
    const char *enable[8];
    uint32_t ne = 0;
    for (int i = 0; want[i]; i++) {
        bool found = false;
        for (uint32_t e = 0; e < ecount; e++)
            if (!strcmp(exts[e].extensionName, want[i])) found = true;
        fprintf(stderr, "ext %-32s %s\n", want[i], found ? "yes" : "no");
        if (found) enable[ne++] = want[i];
    }
    free(exts);

    uint32_t qn = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(phys[0], &qn, NULL);
    VkQueueFamilyProperties *q = calloc(qn, sizeof(*q));
    vkGetPhysicalDeviceQueueFamilyProperties(phys[0], &qn, q);
    uint32_t family = 0;
    for (uint32_t i = 0; i < qn; i++)
        if (q[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { family = i; break; }
    free(q);

    float pri = 1.0f;
    VkDeviceQueueCreateInfo qci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = family,
        .queueCount = 1,
        .pQueuePriorities = &pri,
    };
    VkDeviceCreateInfo dci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &qci,
        .enabledExtensionCount = ne,
        .ppEnabledExtensionNames = enable,
    };
    p_get_format2 = (PFN_vkGetPhysicalDeviceImageFormatProperties2)
        vkGetInstanceProcAddr(inst, "vkGetPhysicalDeviceImageFormatProperties2");
    if (!p_get_format2) {
        fprintf(stderr, "vkGetPhysicalDeviceImageFormatProperties2 missing\n");
        return 1;
    }
    VkDevice dev;
    VkResult r = vkCreateDevice(phys[0], &dci, NULL, &dev);
    fprintf(stderr, "vkCreateDevice = %d\n", r);
    if (r != VK_SUCCESS) return 1;
    p_get_fd = (PFN_vkGetMemoryFdKHR)vkGetDeviceProcAddr(dev, "vkGetMemoryFdKHR");
    if (!p_get_fd) {
        fprintf(stderr, "vkGetMemoryFdKHR missing\n");
        return 1;
    }

    list_modifiers(phys[0], VK_FORMAT_B8G8R8A8_UNORM);
    list_modifiers(phys[0], VK_FORMAT_R8G8B8A8_UNORM);
    query_handle(phys[0], VK_FORMAT_B8G8R8A8_UNORM, VK_IMAGE_TILING_LINEAR, 0,
                 VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT);
    query_handle(phys[0], VK_FORMAT_B8G8R8A8_UNORM, VK_IMAGE_TILING_OPTIMAL, 0,
                 VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT);
    query_handle(phys[0], VK_FORMAT_B8G8R8A8_UNORM, VK_IMAGE_TILING_LINEAR, 0,
                 VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT);
    query_handle(phys[0], VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TILING_LINEAR, 0,
                 VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT);
    query_plain(phys[0], VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TILING_LINEAR,
                VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
    query_plain(phys[0], VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TILING_OPTIMAL,
                VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
    query_plain(phys[0], VK_FORMAT_B8G8R8A8_UNORM, VK_IMAGE_TILING_LINEAR,
                VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
    query_plain(phys[0], VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TILING_LINEAR,
                VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                VK_IMAGE_USAGE_SAMPLED_BIT, 0);
    query_handle(phys[0], VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TILING_LINEAR, 0,
                 VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT);
    query_handle(phys[0], VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TILING_OPTIMAL, 0,
                 VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT);
    query_handle(phys[0], VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
                 0x0800000000000041ull, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT);
    test_export(phys[0], dev, VK_NULL_HANDLE, VK_FORMAT_R8G8B8A8_UNORM,
                VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT, 0x0800000000000041ull,
                VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT);
    test_export(phys[0], dev, VK_NULL_HANDLE, VK_FORMAT_B8G8R8A8_UNORM,
                VK_IMAGE_TILING_OPTIMAL, 0,
                VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT);

    vkDestroyDevice(dev, NULL);
    vkDestroyInstance(inst, NULL);
    return 0;
}
