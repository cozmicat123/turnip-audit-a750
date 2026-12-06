#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s <lib.so>\n", argv[0]); return 1; }
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!lib) { fprintf(stderr, "dlopen failed: %s\n", dlerror()); return 2; }

    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vk_icdGetInstanceProcAddr");
    if (!gipa) gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
    if (!gipa) { fprintf(stderr, "no gipa\n"); return 3; }

    PFN_vkCreateInstance createInst = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_4 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkInstance inst = VK_NULL_HANDLE;
    VkResult r = createInst(&ici, NULL, &inst);
    if (r != VK_SUCCESS) { fprintf(stderr, "vkCreateInstance failed: %d\n", r); return 4; }

    PFN_vkEnumeratePhysicalDevices enumDevs = (PFN_vkEnumeratePhysicalDevices)gipa(inst, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceProperties2 getProps2 = (PFN_vkGetPhysicalDeviceProperties2)gipa(inst, "vkGetPhysicalDeviceProperties2");
    PFN_vkGetPhysicalDeviceFeatures getFeats = (PFN_vkGetPhysicalDeviceFeatures)gipa(inst, "vkGetPhysicalDeviceFeatures");
    PFN_vkGetPhysicalDeviceMemoryProperties2 getMem2 = (PFN_vkGetPhysicalDeviceMemoryProperties2)gipa(inst, "vkGetPhysicalDeviceMemoryProperties2");
    PFN_vkEnumerateDeviceExtensionProperties enumExts = (PFN_vkEnumerateDeviceExtensionProperties)gipa(inst, "vkEnumerateDeviceExtensionProperties");
    PFN_vkDestroyInstance destroyInst = (PFN_vkDestroyInstance)gipa(inst, "vkDestroyInstance");

    uint32_t count = 1;
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    enumDevs(inst, &count, &pd);
    if (!count) { fprintf(stderr, "no physical device\n"); return 5; }

    VkPhysicalDeviceDriverProperties dp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
    VkPhysicalDeviceSubgroupProperties sp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, .pNext = &dp };
    VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &sp };
    getProps2(pd, &p2);
    VkPhysicalDeviceProperties *p = &p2.properties;

    VkPhysicalDeviceFeatures f;
    getFeats(pd, &f);

    VkPhysicalDeviceMemoryBudgetPropertiesEXT mb = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT };
    VkPhysicalDeviceMemoryProperties2 mp2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &mb };
    getMem2(pd, &mp2);

    printf("deviceName=%s\n", p->deviceName);
    printf("apiVersion=%u.%u.%u\n", VK_VERSION_MAJOR(p->apiVersion), VK_VERSION_MINOR(p->apiVersion), VK_VERSION_PATCH(p->apiVersion));
    printf("driverName=%s\n", dp.driverName);
    printf("driverInfo=%s\n", dp.driverInfo);
    printf("maxComputeSharedMemorySize=%u\n", p->limits.maxComputeSharedMemorySize);
    printf("maxComputeWorkGroupInvocations=%u\n", p->limits.maxComputeWorkGroupInvocations);
    printf("subgroupSize=%u\n", sp.subgroupSize);
    printf("sampleRateShading=%u\n", f.sampleRateShading);
    printf("textureCompressionBC=%u\n", f.textureCompressionBC);
    printf("heap0_size_MB=%llu\n", (unsigned long long)(mp2.memoryProperties.memoryHeaps[0].size / (1024*1024)));
    printf("heap0_budget_MB=%llu\n", (unsigned long long)(mb.heapBudget[0] / (1024*1024)));
    printf("heap0_usage_MB=%llu\n", (unsigned long long)(mb.heapUsage[0] / (1024*1024)));

    uint32_t ec = 0;
    enumExts(pd, NULL, &ec, NULL);
    VkExtensionProperties *exts = calloc(ec, sizeof(*exts));
    enumExts(pd, NULL, &ec, exts);
    const char **names = calloc(ec, sizeof(char*));
    for (uint32_t i = 0; i < ec; i++) names[i] = exts[i].extensionName;
    qsort(names, ec, sizeof(char*), cmp_str);
    printf("ext_count=%u\n", ec);
    for (uint32_t i = 0; i < ec; i++) printf("EXT:%s\n", names[i]);

    destroyInst(inst, NULL);
    return 0;
}
