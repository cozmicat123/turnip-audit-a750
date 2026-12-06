#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include <hardware/hwvulkan.h>

static double now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
}

static void run_case(const char *tag, VkDevice dev, VkQueue q, VkCommandBuffer cb,
                     PFN_vkCreateSemaphore p_cs, PFN_vkDestroySemaphore p_ds,
                     PFN_vkQueueSubmit p_sub, PFN_vkGetSemaphoreCounterValue p_get,
                     PFN_vkWaitSemaphores p_wait, PFN_vkQueueWaitIdle p_idle) {
    VkSemaphoreTypeCreateInfo stci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE, .initialValue = 0 };
    VkSemaphoreCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &stci };
    VkSemaphore sem = VK_NULL_HANDLE;
    p_cs(dev, &sci, NULL, &sem);

    const int N = 200;
    double sub_us = 0, qry_us = 0, wait_us = 0;
    double t0 = now_us();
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
        double a = now_us();
        VkResult r = p_sub(q, 1, &si, VK_NULL_HANDLE);
        sub_us += now_us() - a;
        if (r != VK_SUCCESS) { printf("%s err=%d\n", tag, r); break; }

        uint64_t cur = 0;
        a = now_us();
        p_get(dev, sem, &cur);
        qry_us += now_us() - a;

        if (i > 8) {
            uint64_t wv = (uint64_t)(i - 8);
            VkSemaphoreWaitInfo wi = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO, .semaphoreCount = 1, .pSemaphores = &sem, .pValues = &wv };
            a = now_us();
            p_wait(dev, &wi, 5000000000ULL);
            wait_us += now_us() - a;
        }
    }
    p_idle(q);
    double tot_us = now_us() - t0;
    p_ds(dev, sem, NULL);
    printf("  %-8s total=%.2fms | submit=%.1fus/op query=%.1fus/op wait=%.1fus/op\n",
           tag, tot_us / 1000.0, sub_us / N, qry_us / N, wait_us / (N - 8));
}

int main(int argc, char **argv) {
    if (argc < 2) return 1;
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!lib) return 2;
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
    DLOAD(vkCreateBuffer); DLOAD(vkDestroyBuffer); DLOAD(vkGetBufferMemoryRequirements);
    DLOAD(vkAllocateMemory); DLOAD(vkFreeMemory); DLOAD(vkBindBufferMemory); DLOAD(vkCmdFillBuffer);
    DLOAD(vkCreateSemaphore); DLOAD(vkDestroySemaphore); DLOAD(vkQueueSubmit);
    DLOAD(vkWaitSemaphores); DLOAD(vkGetSemaphoreCounterValue); DLOAD(vkQueueWaitIdle);

    VkQueue q = VK_NULL_HANDLE; p_vkGetDeviceQueue(dev, 0, 0, &q);
    VkCommandPoolCreateInfo cpci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = 0 };
    VkCommandPool pool = VK_NULL_HANDLE; p_vkCreateCommandPool(dev, &cpci, NULL, &pool);

    VkCommandBuffer cbs[2];
    VkCommandBufferAllocateInfo cbai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 2 };
    p_vkAllocateCommandBuffers(dev, &cbai, cbs);
    VkCommandBufferBeginInfo cbbi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT };

    p_vkBeginCommandBuffer(cbs[0], &cbbi);
    p_vkEndCommandBuffer(cbs[0]);

    VkBuffer buf = VK_NULL_HANDLE;
    VkBufferCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 256 * 1024, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
    p_vkCreateBuffer(dev, &bci, NULL, &buf);
    VkMemoryRequirements mr = {0}; p_vkGetBufferMemoryRequirements(dev, buf, &mr);
    uint32_t mti = 0; while (mti < 32 && !(mr.memoryTypeBits & (1u << mti))) mti++;
    VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = mti };
    VkDeviceMemory mem = VK_NULL_HANDLE; p_vkAllocateMemory(dev, &mai, NULL, &mem);
    p_vkBindBufferMemory(dev, buf, mem, 0);

    p_vkBeginCommandBuffer(cbs[1], &cbbi);
    p_vkCmdFillBuffer(cbs[1], buf, 0, 256 * 1024, 0xdeadbeef);
    p_vkEndCommandBuffer(cbs[1]);

    run_case("empty_cb", dev, q, cbs[0], p_vkCreateSemaphore, p_vkDestroySemaphore, p_vkQueueSubmit, p_vkGetSemaphoreCounterValue, p_vkWaitSemaphores, p_vkQueueWaitIdle);
    run_case("fill256k", dev, q, cbs[1], p_vkCreateSemaphore, p_vkDestroySemaphore, p_vkQueueSubmit, p_vkGetSemaphoreCounterValue, p_vkWaitSemaphores, p_vkQueueWaitIdle);

    p_vkDestroyBuffer(dev, buf, NULL);
    p_vkFreeMemory(dev, mem, NULL);
    p_vkDestroyCommandPool(dev, pool, NULL);
    p_vkDestroyDevice(dev, NULL);
    p_vkDestroyInstance(inst, NULL);
    return 0;
}
