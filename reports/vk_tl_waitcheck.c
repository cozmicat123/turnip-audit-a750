#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include <hardware/hwvulkan.h>

static double now_us(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
}

int main(int argc, char **argv) {
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    hwvulkan_module_t *mod = (hwvulkan_module_t *)dlsym(lib, HAL_MODULE_INFO_SYM_AS_STR);
    hwvulkan_device_t *hwdev = NULL;
    mod->common.methods->open(&mod->common, HWVULKAN_DEVICE_0, (hw_device_t **)&hwdev);
    PFN_vkGetInstanceProcAddr gipa = hwdev->GetInstanceProcAddr;
    PFN_vkCreateInstance p_ci = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_4 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkInstance inst = VK_NULL_HANDLE; p_ci(&ici, NULL, &inst);

    #define IL(n) PFN_##n p_##n = (PFN_##n)gipa(inst, #n)
    IL(vkEnumeratePhysicalDevices); IL(vkCreateDevice); IL(vkDestroyDevice); IL(vkGetDeviceProcAddr); IL(vkDestroyInstance);
    uint32_t cnt = 1; VkPhysicalDevice pd = VK_NULL_HANDLE; p_vkEnumeratePhysicalDevices(inst, &cnt, &pd);
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = 0, .queueCount = 1, .pQueuePriorities = &prio };
    VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .timelineSemaphore = VK_TRUE };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f12, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci };
    VkDevice dev = VK_NULL_HANDLE; p_vkCreateDevice(pd, &dci, NULL, &dev);

    #define DL(n) PFN_##n p_##n = (PFN_##n)p_vkGetDeviceProcAddr(dev, #n)
    DL(vkGetDeviceQueue); DL(vkCreateCommandPool); DL(vkDestroyCommandPool);
    DL(vkAllocateCommandBuffers); DL(vkBeginCommandBuffer); DL(vkEndCommandBuffer);
    DL(vkCreateSemaphore); DL(vkDestroySemaphore); DL(vkSignalSemaphore);
    DL(vkQueueSubmit); DL(vkWaitSemaphores); DL(vkQueueWaitIdle);

    VkQueue q = VK_NULL_HANDLE; p_vkGetDeviceQueue(dev, 0, 0, &q);
    VkCommandPoolCreateInfo cpci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = 0 };
    VkCommandPool pool = VK_NULL_HANDLE; p_vkCreateCommandPool(dev, &cpci, NULL, &pool);
    VkCommandBuffer cb = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo cbai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    p_vkAllocateCommandBuffers(dev, &cbai, &cb);
    VkCommandBufferBeginInfo cbbi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT };
    p_vkBeginCommandBuffer(cb, &cbbi); p_vkEndCommandBuffer(cb);

    VkSemaphoreTypeCreateInfo stci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE, .initialValue = 100 };
    VkSemaphoreCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &stci };
    VkSemaphore sem = VK_NULL_HANDLE; p_vkCreateSemaphore(dev, &sci, NULL, &sem);

    uint64_t v = 100;
    VkSemaphoreWaitInfo wi = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO, .semaphoreCount = 1, .pSemaphores = &sem, .pValues = &v };
    double a = now_us();
    for (int i = 0; i < 200; i++) p_vkWaitSemaphores(dev, &wi, 5000000000ULL);
    double already_us = (now_us() - a) / 200.0;

    // Submit 1 empty CB and wait immediately (measures single GPU roundtrip + signal wakeup)
    double rt_us = 0;
    for (int i = 1; i <= 50; i++) {
        uint64_t sig = 100 + (uint64_t)i;
        VkTimelineSemaphoreSubmitInfo tssi = { .sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO, .signalSemaphoreValueCount = 1, .pSignalSemaphoreValues = &sig };
        VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .pNext = &tssi, .commandBufferCount = 1, .pCommandBuffers = &cb, .signalSemaphoreCount = 1, .pSignalSemaphores = &sem };
        VkSemaphoreWaitInfo wi2 = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO, .semaphoreCount = 1, .pSemaphores = &sem, .pValues = &sig };
        double t0 = now_us();
        p_vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE);
        p_vkWaitSemaphores(dev, &wi2, 5000000000ULL);
        rt_us += now_us() - t0;
    }
    printf("already_signaled_wait=%.1fus/op | single_submit_to_signal_roundtrip=%.1fus/op\n", already_us, rt_us / 50.0);

    p_vkDestroySemaphore(dev, sem, NULL); p_vkDestroyCommandPool(dev, pool, NULL);
    p_vkDestroyDevice(dev, NULL); p_vkDestroyInstance(inst, NULL);
    return 0;
}
