#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *vtype(VkPhysicalDeviceType t) {
    switch (t) {
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "integrated";
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "discrete";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "virtual";
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return "cpu";
    default: return "other";
    }
}

int main(void) {
    VkApplicationInfo app = {0};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "vkprobe";
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    VkInstance inst = VK_NULL_HANDLE;
    VkResult r = vkCreateInstance(&ci, NULL, &inst);
    if (r != VK_SUCCESS) { printf("vkCreateInstance: %d\n", r); return 1; }
    uint32_t n = 0;
    r = vkEnumeratePhysicalDevices(inst, &n, NULL);
    printf("vkEnumeratePhysicalDevices: %d, count=%u\n", r, n);
    if (n == 0) return 2;
    VkPhysicalDevice *dev = calloc(n, sizeof(*dev));
    vkEnumeratePhysicalDevices(inst, &n, dev);
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(dev[i], &p);
        printf("device[%u]: %s type=%s api=%u.%u.%u driver=%u.%u.%u vendor=%04x device=%04x\n",
               i, p.deviceName, vtype(p.deviceType), VK_API_VERSION_MAJOR(p.apiVersion),
               VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion),
               VK_API_VERSION_MAJOR(p.driverVersion), VK_API_VERSION_MINOR(p.driverVersion),
               VK_API_VERSION_PATCH(p.driverVersion), p.vendorID, p.deviceID);
        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(dev[i], &qn, NULL);
        VkQueueFamilyProperties *q = calloc(qn, sizeof(*q));
        vkGetPhysicalDeviceQueueFamilyProperties(dev[i], &qn, q);
        for (uint32_t j = 0; j < qn; j++)
            printf("  queue[%u]: flags=0x%x count=%u\n", j, q[j].queueFlags, q[j].queueCount);
        free(q);
        uint32_t en = 0;
        vkEnumerateDeviceExtensionProperties(dev[i], NULL, &en, NULL);
        VkExtensionProperties *e = calloc(en, sizeof(*e));
        vkEnumerateDeviceExtensionProperties(dev[i], NULL, &en, e);
        printf("  extensions=%u\n", en);
        for (uint32_t j = 0; j < en; j++) printf("    %s\n", e[j].extensionName);
        free(e);
    }
    free(dev);
    vkDestroyInstance(inst, NULL);
    return 0;
}
