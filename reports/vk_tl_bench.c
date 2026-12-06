#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include <hardware/hwvulkan.h>

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

int main(int argc, char **argv) {
    if (argc < 2) return 1;
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!lib) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 2; }
    hwvulkan_module_t *mod = (hwvulkan_module_t *)dlsym(lib, HAL_MODULE_INFO_SYM_AS_STR);
    hwvulkan_device_t *hwdev = NULL;
    if (!mod || mod->common.methods->open(&mod->common, HWVULKAN_DEVICE_0, (hw_device_t **)&hwdev) != 0) return 3;

    PFN_vkGetInstanceProcAddr gipa = hwdev->GetInstanceProcAddr;
    PFN_vkCreateInstance p_ci = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_4 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkInstance inst = VK_NULL_HANDLE;
    if (p_ci(&ici, NULL, &inst) != VK_SUCCESS) return 4;

    #define ILOAD(n) PFN_##n p_##n = (PFN_##n)gipa(inst, #n)
    ILOAD(vkEnumeratePhysicalDevices); ILOAD(vkCreateDevice); ILOAD(vkDestroyDevice);
    ILOAD(vkGetDeviceProcAddr); ILOAD(vkDestroyInstance);

    uint32_t cnt = 1; VkPhysicalDevice pd = VK_NULL_HANDLE;
    p_vkEnumeratePhysicalDevices(inst, &cnt, &pd);
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = 0, .queueCount = 1, .pQueuePriorities = &prio };
    VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .timelineSemaphore = VK_TRUE };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f12, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci };
    VkDevice dev = VK_NULL_HANDLE;
    if (p_vkCreateDevice(pd, &dci, NULL, &dev) != VK_SUCCESS) return 5;

    #define DLOAD(n) PFN_##n p_##n = (PFN_##n)p_vkGetDeviceProcAddr(dev, #n)
    DLOAD(vkGetDeviceQueue); DLOAD(vkCreateCommandPool); DLOAD(vkDestroyCommandPool);
    DLOAD(vkAllocateCommandBuffers); DLOAD(vkBeginCommandBuffer); DLOAD(vkEndCommandBuffer);
    DLOAD(vkCreateFence); DLOAD(vkDestroyFence); DLOAD(vkWaitForFences); DLOAD(vkResetFences);
    DLOAD(vkCreateSemaphore); DLOAD(vkDestroySemaphore); DLOAD(vkQueueSubmit);
    DLOAD(vkWaitSemaphores); DLOAD(vkGetSemaphoreCounterValue); DLOAD(vkQueueWaitIdle);

    VkQueue q = VK_NULL_HANDLE; p_vkGetDeviceQueue(dev, 0, 0, &q);
    VkCommandPoolCreateInfo cpci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = 0 };
    VkCommandPool pool = VK_NULL_HANDLE; p_vkCreateCommandPool(dev, &cpci, NULL, &pool);
    VkCommandBufferAllocateInfo cbai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    VkCommandBuffer cb = VK_NULL_HANDLE; p_vkAllocateCommandBuffers(dev, &cbai, &cb);
    VkCommandBufferBeginInfo cbbi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT };
    p_vkBeginCommandBuffer(cb, &cbbi); p_vkEndCommandBuffer(cb);

    const int N = 400;
    VkFence fences[5];
    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    for (int i = 0; i < 5; i++) p_vkCreateFence(dev, &fci, NULL, &fences[i]);

    double fa0 = now_ms();
    for (int i = 0; i < N; i++) {
        int idx = i % 5;
        if (i >= 5) {
            p_vkWaitForFences(dev, 1, &fences[idx], VK_TRUE, 5000000000ULL);
            p_vkResetFences(dev, 1, &fences[idx]);
        }
        VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
        p_vkQueueSubmit(q, 1, &si, fences[idx]);
    }
    p_vkQueueWaitIdle(q);
    double fa1 = now_ms();
    for (int i = 0; i < 5; i++) p_vkDestroyFence(dev, fences[i], NULL);
    printf("fence_400=%.2f_ms (%.1f_us/sub) | ", fa1 - fa0, ((fa1 - fa0) * 1000.0) / N);
    fflush(stdout);

    VkSemaphoreTypeCreateInfo stci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE, .initialValue = 0 };
    VkSemaphoreCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &stci };
    VkSemaphore sem = VK_NULL_HANDLE; p_vkCreateSemaphore(dev, &sci, NULL, &sem);

    double t0 = now_ms();
    for (int i = 1; i <= N; i++) {
        uint64_t sig = (uint64_t)i;
        VkTimelineSemaphoreSubmitInfo tssi = {
            .sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
            .signalSemaphoreValueCount = 1, .pSignalSemaphoreValues = &sig
        };
        VkSubmitInfo si = {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .pNext = &tssi,
            .commandBufferCount = 1, .pCommandBuffers = &cb,
            .signalSemaphoreCount = 1, .pSignalSemaphores = &sem
        };
        if (p_vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS) break;
        uint64_t cur = 0; p_vkGetSemaphoreCounterValue(dev, sem, &cur);
        if (i > 4) {
            uint64_t wv = (uint64_t)(i - 4);
            VkSemaphoreWaitInfo wi = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO, .semaphoreCount = 1, .pSemaphores = &sem, .pValues = &wv };
            p_vkWaitSemaphores(dev, &wi, 5000000000ULL);
        }
    }
    p_vkQueueWaitIdle(q);
    double t1 = now_ms();
    printf("tl_400=%.2f_ms (%.1f_us/sub) | ", t1 - t0, ((t1 - t0) * 1000.0) / N);
    fflush(stdout);

    uint64_t final_v = 0; p_vkGetSemaphoreCounterValue(dev, sem, &final_v);
    double p0 = now_ms();
    int timeouts = 0;
    uint64_t future = final_v + 1;
    VkSemaphoreWaitInfo wi0 = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO, .semaphoreCount = 1, .pSemaphores = &sem, .pValues = &future };
    for (int i = 0; i < 200; i++) {
        if (p_vkWaitSemaphores(dev, &wi0, 0) == VK_TIMEOUT) timeouts++;
    }
    double p1 = now_ms();
    printf("poll0_200=%.2f_ms (to=%d)\n", p1 - p0, timeouts);

    p_vkDestroySemaphore(dev, sem, NULL);
    p_vkDestroyCommandPool(dev, pool, NULL);
    p_vkDestroyDevice(dev, NULL);
    p_vkDestroyInstance(inst, NULL);
    return 0;
}
