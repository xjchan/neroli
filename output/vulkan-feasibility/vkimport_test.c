/* Can a DRM dumb buffer be imported as a Vulkan image (zero-copy scanout)?
 *
 * The EasyCast libmali build reports no external-memory support in
 * vkGetPhysicalDeviceImageFormatProperties2(), but the query may be wrong: this
 * test imports a dumb buffer through VK_EXT_external_memory_dma_buf, clears the
 * image on the GPU and checks the dumb buffer's memory for the colour.
 *
 *   VK_ICD_FILENAMES=.../mali.json VK_DRIVER_FILES=.../mali.json ./vkimport_test
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <libdrm/drm.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <vulkan/vulkan.h>

int main(void) {
    int drm = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (drm < 0) { perror("open card0"); return 1; }

    const uint32_t W = 640, H = 480;
    struct drm_mode_create_dumb create = { .height = H, .width = W, .bpp = 32 };
    if (drmIoctl(drm, DRM_IOCTL_MODE_CREATE_DUMB, &create) != 0) { perror("create dumb"); return 1; }
    struct drm_mode_map_dumb map = { .handle = create.handle };
    if (drmIoctl(drm, DRM_IOCTL_MODE_MAP_DUMB, &map) != 0) { perror("map dumb"); return 1; }
    void *pixels = mmap(NULL, create.size, PROT_READ | PROT_WRITE, MAP_SHARED, drm, map.offset);
    if (pixels == MAP_FAILED) { perror("mmap dumb"); return 1; }
    memset(pixels, 0x11, create.size);
    int fd = -1;
    if (drmPrimeHandleToFD(drm, create.handle, DRM_CLOEXEC, &fd) != 0) { perror("prime fd"); return 1; }
    printf("dumb handle=%u pitch=%u size=%llu fd=%d\n", create.handle, create.pitch,
           (unsigned long long)create.size, fd);

    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                              .apiVersion = VK_API_VERSION_1_1 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                                 .pApplicationInfo = &app };
    VkInstance inst;
    if (vkCreateInstance(&ici, NULL, &inst) != VK_SUCCESS) { printf("instance failed\n"); return 1; }
    uint32_t n = 1;
    VkPhysicalDevice phys;
    vkEnumeratePhysicalDevices(inst, &n, &phys);

    uint32_t ec = 0;
    vkEnumerateDeviceExtensionProperties(phys, NULL, &ec, NULL);
    VkExtensionProperties *exts = calloc(ec, sizeof(*exts));
    vkEnumerateDeviceExtensionProperties(phys, NULL, &ec, exts);
    const char *enable[8];
    uint32_t ne = 0;
    const char *want[] = { VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME,
                           VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
                           VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME, NULL };
    for (int i = 0; want[i]; i++)
        for (uint32_t e = 0; e < ec; e++)
            if (!strcmp(exts[e].extensionName, want[i])) { enable[ne++] = want[i]; break; }
    free(exts);
    printf("enabling %u external-memory extensions\n", ne);

    float pri = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                    .queueFamilyIndex = 0, .queueCount = 1, .pQueuePriorities = &pri };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                               .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
                               .enabledExtensionCount = ne, .ppEnabledExtensionNames = enable };
    VkDevice dev;
    VkResult r = vkCreateDevice(phys, &dci, NULL, &dev);
    printf("vkCreateDevice = %d\n", r);
    if (r != VK_SUCCESS) return 1;
    VkQueue queue;
    vkGetDeviceQueue(dev, 0, 0, &queue);

    VkExternalMemoryImageCreateInfo emi = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
    };
    VkImageCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = &emi,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = { W, H, 1 },
        .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_LINEAR,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VkImage img;
    r = vkCreateImage(dev, &ci, NULL, &img);
    printf("vkCreateImage(import) = %d\n", r);
    if (r != VK_SUCCESS) return 1;

    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev, img, &req);
    printf("image memory: size=%llu typeBits=%x\n", (unsigned long long)req.size, req.memoryTypeBits);

    VkMemoryDedicatedAllocateInfo ded = { .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
                                          .image = img };
    VkImportMemoryFdInfoKHR imp = {
        .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,
        .pNext = &ded,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
        .fd = fd,
    };
    VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &imp,
                                .allocationSize = req.size };
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    for (uint32_t m = 0; m < mp.memoryTypeCount; m++)
        if (req.memoryTypeBits & (1u << m)) {
            VkMemoryPropertyFlags f = mp.memoryTypes[m].propertyFlags;
            printf("  memory type %u: flags %x\n", m, f);
        }
    ai.memoryTypeIndex = 0;
    for (uint32_t m = 0; m < mp.memoryTypeCount; m++)
        if ((req.memoryTypeBits & (1u << m)) &&
            (mp.memoryTypes[m].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) { ai.memoryTypeIndex = m; break; }
    VkDeviceMemory mem;
    r = vkAllocateMemory(dev, &ai, NULL, &mem);
    printf("vkAllocateMemory(import fd %d) = %d\n", fd, r);
    if (r != VK_SUCCESS) return 1;
    r = vkBindImageMemory(dev, img, mem, 0);
    printf("vkBindImageMemory = %d\n", r);
    if (r != VK_SUCCESS) return 1;

    VkCommandPoolCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                    .queueFamilyIndex = 0 };
    VkCommandPool pool;
    vkCreateCommandPool(dev, &pci, NULL, &pool);
    VkCommandBufferAllocateInfo cbi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                        .commandPool = pool, .commandBufferCount = 1,
                                        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY };
    VkCommandBuffer cb;
    vkAllocateCommandBuffers(dev, &cbi, &cb);
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    vkBeginCommandBuffer(cb, &bi);
    VkImageMemoryBarrier b = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = 0, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = img, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
    };
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, NULL, 0, NULL, 1, &b);
    VkClearColorValue red = { .float32 = { 0.0f, 0.0f, 1.0f, 1.0f } }; /* bytes R=0,G=0,B=255,A=255 */
    VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdClearColorImage(cb, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &red, 1, &range);
    vkEndCommandBuffer(cb);
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1,
                        .pCommandBuffers = &cb };
    vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(queue);
    printf("cleared image to blue, queue idle\n");

    /* The CPU view of the dumb buffer: 0x11 fill changed? */
    const unsigned char *p = pixels;
    size_t changed = 0, blue = 0;
    for (uint32_t y = 0; y < H; y++) {
        const unsigned char *row = p + (size_t)y * create.pitch;
        for (uint32_t x = 0; x < W; x++) {
            const unsigned char *t = row + x * 4;
            if (t[0] != 0x11 || t[1] != 0x11 || t[2] != 0x11 || t[3] != 0x11) changed++;
            if (t[0] == 0 && t[1] == 0 && t[2] == 255) blue++;
        }
    }
    printf("dumb pixels changed=%zu blue=%zu of %u\n", changed, blue, W * H);

    vkDeviceWaitIdle(dev);
    vkDestroyCommandPool(dev, pool, NULL);
    vkDestroyImage(dev, img, NULL);
    vkFreeMemory(dev, mem, NULL);
    vkDestroyDevice(dev, NULL);
    vkDestroyInstance(inst, NULL);
    munmap(pixels, create.size);
    close(fd);
    return blue > (size_t)W * H / 2 ? 0 : 2;
}
