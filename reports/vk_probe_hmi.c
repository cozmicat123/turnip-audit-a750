#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include <hardware/hwvulkan.h>

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static uint64_t get_img_size(PFN_vkCreateImage createImg, PFN_vkGetImageMemoryRequirements getReq,
                             PFN_vkDestroyImage destroyImg, VkDevice dev,
                             VkImageCreateFlags flags, const VkFormat *fmts, uint32_t fmtCount) {
    VkImageFormatListCreateInfo fl = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO,
        .viewFormatCount = fmtCount,
        .pViewFormats = fmts,
    };
    VkImageCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = fmtCount ? &fl : NULL,
        .flags = flags,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = { 1024, 1024, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VkImage img = VK_NULL_HANDLE;
    if (createImg(dev, &ici, NULL, &img) != VK_SUCCESS) return 0;
    VkMemoryRequirements req = {0};
    getReq(dev, img, &req);
    destroyImg(dev, img, NULL);
    return req.size;
}

int main(int argc, char **argv) {
    if (argc < 2) return 1;
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!lib) { fprintf(stderr, "dlopen failed: %s\n", dlerror()); return 2; }

    hwvulkan_module_t *mod = (hwvulkan_module_t *)dlsym(lib, HAL_MODULE_INFO_SYM_AS_STR);
    if (!mod || !mod->common.methods || !mod->common.methods->open) {
        fprintf(stderr, "HMI open missing\n"); return 3;
    }
    hwvulkan_device_t *hwdev = NULL;
    int rc = mod->common.methods->open(&mod->common, HWVULKAN_DEVICE_0, (hw_device_t **)&hwdev);
    if (rc != 0 || !hwdev) { fprintf(stderr, "HMI open failed: %d\n", rc); return 4; }

    PFN_vkGetInstanceProcAddr gipa = hwdev->GetInstanceProcAddr;
    PFN_vkCreateInstance p_vkCreateInstance = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    if (!p_vkCreateInstance) { fprintf(stderr, "no vkCreateInstance\n"); return 5; }

    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_4 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkInstance inst = VK_NULL_HANDLE;
    VkResult r = p_vkCreateInstance(&ici, NULL, &inst);
    if (r != VK_SUCCESS) { fprintf(stderr, "CreateInstance failed: %d\n", r); return 6; }

    #define LOAD(n) PFN_##n p_##n = (PFN_##n)gipa(inst, #n)
    LOAD(vkEnumeratePhysicalDevices);
    LOAD(vkGetPhysicalDeviceProperties2);
    LOAD(vkGetPhysicalDeviceFeatures2);
    LOAD(vkGetPhysicalDeviceMemoryProperties2);
    LOAD(vkEnumerateDeviceExtensionProperties);
    LOAD(vkCreateDevice);
    LOAD(vkDestroyDevice);
    LOAD(vkGetDeviceProcAddr);
    LOAD(vkDestroyInstance);

    uint32_t count = 1;
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    p_vkEnumeratePhysicalDevices(inst, &count, &pd);
    if (!count) { fprintf(stderr, "no pd\n"); return 7; }

    VkPhysicalDeviceDriverProperties dp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
    VkPhysicalDeviceSubgroupProperties sp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, .pNext = &dp };
    VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &sp };
    p_vkGetPhysicalDeviceProperties2(pd, &p2);
    VkPhysicalDeviceProperties *p = &p2.properties;

    VkPhysicalDeviceMeshShaderFeaturesEXT msf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT };
    VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT gplf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT, .pNext = &msf };
    VkPhysicalDeviceVulkan13Features f13 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .pNext = &gplf };
    VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = &f13 };
    VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f12 };
    p_vkGetPhysicalDeviceFeatures2(pd, &f2);

    printf("deviceName=%s\n", p->deviceName);
    printf("apiVersion=%u.%u.%u\n", VK_VERSION_MAJOR(p->apiVersion), VK_VERSION_MINOR(p->apiVersion), VK_VERSION_PATCH(p->apiVersion));
    printf("driverInfo=%s\n", dp.driverInfo);
    printf("pipelineCacheUUID=");
    for (int i = 0; i < VK_UUID_SIZE; i++) printf("%02x", p->pipelineCacheUUID[i]);
    printf("\n");
    printf("maxComputeSharedMemorySize=%u\n", p->limits.maxComputeSharedMemorySize);
    printf("maxComputeWorkGroupInvocations=%u\n", p->limits.maxComputeWorkGroupInvocations);
    printf("subgroupSize=%u\n", sp.subgroupSize);
    printf("sampleRateShading=%u\n", f2.features.sampleRateShading);
    printf("textureCompressionBC=%u\n", f2.features.textureCompressionBC);
    printf("timelineSemaphore=%u\n", f12.timelineSemaphore);
    printf("dynamicRendering=%u\n", f13.dynamicRendering);
    printf("synchronization2=%u\n", f13.synchronization2);
    printf("graphicsPipelineLibrary=%u\n", gplf.graphicsPipelineLibrary);
    printf("meshShader=%u taskShader=%u\n", msf.meshShader, msf.taskShader);

    uint32_t ec = 0;
    p_vkEnumerateDeviceExtensionProperties(pd, NULL, &ec, NULL);
    VkExtensionProperties *exts = calloc(ec, sizeof(*exts));
    p_vkEnumerateDeviceExtensionProperties(pd, NULL, &ec, exts);
    const char **names = calloc(ec, sizeof(char *));
    for (uint32_t i = 0; i < ec; i++) names[i] = exts[i].extensionName;
    qsort(names, ec, sizeof(char *), cmp_str);
    printf("ext_count=%u\n", ec);

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = 0, .queueCount = 1, .pQueuePriorities = &prio };
    VkPhysicalDeviceVulkan12Features en12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .timelineSemaphore = VK_TRUE };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &en12, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci };
    VkDevice dev = VK_NULL_HANDLE;
    r = p_vkCreateDevice(pd, &dci, NULL, &dev);
    printf("vkCreateDevice=%d\n", r);
    if (r == VK_SUCCESS) {
        #define DLOAD(n) PFN_##n p_##n = (PFN_##n)p_vkGetDeviceProcAddr(dev, #n)
        DLOAD(vkAllocateMemory);
        DLOAD(vkFreeMemory);
        DLOAD(vkCreateSemaphore);
        DLOAD(vkDestroySemaphore);
        DLOAD(vkSignalSemaphore);
        DLOAD(vkWaitSemaphores);
        DLOAD(vkGetSemaphoreCounterValue);
        DLOAD(vkCreateImage);
        DLOAD(vkGetImageMemoryRequirements);
        DLOAD(vkDestroyImage);

        VkPhysicalDeviceMemoryBudgetPropertiesEXT mb0 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT };
        VkPhysicalDeviceMemoryProperties2 mp0 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &mb0 };
        p_vkGetPhysicalDeviceMemoryProperties2(pd, &mp0);

        VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = 16ULL * 1024 * 1024, .memoryTypeIndex = 0 };
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkResult mr = p_vkAllocateMemory(dev, &mai, NULL, &mem);

        VkPhysicalDeviceMemoryBudgetPropertiesEXT mb1 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT };
        VkPhysicalDeviceMemoryProperties2 mp1 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &mb1 };
        p_vkGetPhysicalDeviceMemoryProperties2(pd, &mp1);
        if (mr == VK_SUCCESS) p_vkFreeMemory(dev, mem, NULL);

        printf("heap0_size_MB=%llu budget_MB=%llu usage_before_KB=%llu usage_after16M_KB=%llu delta_KB=%lld\n",
               (unsigned long long)(mp0.memoryProperties.memoryHeaps[0].size / (1024*1024)),
               (unsigned long long)(mb0.heapBudget[0] / (1024*1024)),
               (unsigned long long)(mb0.heapUsage[0] / 1024),
               (unsigned long long)(mb1.heapUsage[0] / 1024),
               (long long)((int64_t)mb1.heapUsage[0] - (int64_t)mb0.heapUsage[0]) / 1024);

        VkSemaphoreTypeCreateInfo stci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE, .initialValue = 1 };
        VkSemaphoreCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &stci };
        VkSemaphore sem = VK_NULL_HANDLE;
        VkResult sr = p_vkCreateSemaphore(dev, &sci, NULL, &sem);
        uint64_t val = 0;
        VkResult wr = VK_ERROR_UNKNOWN;
        if (sr == VK_SUCCESS) {
            VkSemaphoreSignalInfo ssi = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO, .semaphore = sem, .value = 42 };
            p_vkSignalSemaphore(dev, &ssi);
            uint64_t wval = 42;
            VkSemaphoreWaitInfo swi = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO, .semaphoreCount = 1, .pSemaphores = &sem, .pValues = &wval };
            wr = p_vkWaitSemaphores(dev, &swi, 1000000000ULL);
            p_vkGetSemaphoreCounterValue(dev, sem, &val);
            p_vkDestroySemaphore(dev, sem, NULL);
        }
        printf("timeline_test create=%d wait=%d val=%llu\n", sr, wr, (unsigned long long)val);

        const VkFormat swap_fmts[2] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM };
        uint64_t sz_base = get_img_size(p_vkCreateImage, p_vkGetImageMemoryRequirements, p_vkDestroyImage, dev, 0, NULL, 0);
        uint64_t sz_mut_swap = get_img_size(p_vkCreateImage, p_vkGetImageMemoryRequirements, p_vkDestroyImage, dev, VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, swap_fmts, 2);
        uint64_t sz_mut_nolist = get_img_size(p_vkCreateImage, p_vkGetImageMemoryRequirements, p_vkDestroyImage, dev, VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, NULL, 0);
        printf("img1024_bytes base=%llu mut_swap=%llu mut_nolist=%llu\n",
               (unsigned long long)sz_base, (unsigned long long)sz_mut_swap, (unsigned long long)sz_mut_nolist);

        p_vkDestroyDevice(dev, NULL);
    }

    for (uint32_t i = 0; i < ec; i++) printf("EXT:%s\n", names[i]);
    p_vkDestroyInstance(inst, NULL);
    return 0;
}
