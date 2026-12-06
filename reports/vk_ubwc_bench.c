#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include <hardware/hwvulkan.h>

#define W 2048
#define H 2048

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static uint32_t find_mem(const VkPhysicalDeviceMemoryProperties *mp, uint32_t bits, VkMemoryPropertyFlags req) {
    for (uint32_t i = 0; i < mp->memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp->memoryTypes[i].propertyFlags & req) == req) return i;
    for (uint32_t i = 0; i < mp->memoryTypeCount; i++)
        if (bits & (1u << i)) return i;
    return 0;
}

static void run_mode(const char *tag, VkDevice dev, VkQueue q, VkCommandPool pool,
                     const VkPhysicalDeviceMemoryProperties *mp, VkBuffer stg, VkImageCreateFlags flags,
                     PFN_vkCreateImage p_ci, PFN_vkDestroyImage p_di, PFN_vkGetImageMemoryRequirements p_gimr,
                     PFN_vkAllocateMemory p_am, PFN_vkFreeMemory p_fm, PFN_vkBindImageMemory p_bim,
                     PFN_vkAllocateCommandBuffers p_acb, PFN_vkFreeCommandBuffers p_fcb,
                     PFN_vkBeginCommandBuffer p_bcb, PFN_vkEndCommandBuffer p_ecb,
                     PFN_vkCmdPipelineBarrier p_bar, PFN_vkCmdCopyBufferToImage p_cb2i,
                     PFN_vkCmdCopyImage p_copy, PFN_vkCmdBlitImage p_blit,
                     PFN_vkQueueSubmit p_sub, PFN_vkQueueWaitIdle p_idle) {
    VkImage imgs[4] = {0};
    VkDeviceMemory mems[4] = {0};
    uint64_t req_sz = 0;
    for (int i = 0; i < 4; i++) {
        VkImageCreateInfo ici = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .flags = flags,
            .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
            .extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED
        };
        if (p_ci(dev, &ici, NULL, &imgs[i]) != VK_SUCCESS) { printf("  %-10s create_fail\n", tag); return; }
        VkMemoryRequirements mr = {0}; p_gimr(dev, imgs[i], &mr);
        req_sz = mr.size;
        VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = mr.size, .memoryTypeIndex = find_mem(mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        p_am(dev, &mai, NULL, &mems[i]);
        p_bim(dev, imgs[i], mems[i], 0);
    }

    VkCommandBuffer cbs[3];
    VkCommandBufferAllocateInfo cbai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 3 };
    p_acb(dev, &cbai, cbs);
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT };

    /* Init layouts & upload realistic smooth gradient to src images 0,1 */
    p_bcb(cbs[0], &bi);
    for (int i = 0; i < 4; i++) {
        VkImageMemoryBarrier b = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = imgs[i], .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        p_bar(cbs[0], VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    }
    VkBufferImageCopy bic = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { W, H, 1 } };
    p_cb2i(cbs[0], stg, imgs[0], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
    p_cb2i(cbs[0], stg, imgs[1], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
    for (int i = 0; i < 2; i++) {
        VkImageMemoryBarrier b = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = imgs[i], .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        p_bar(cbs[0], VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    }
    p_ecb(cbs[0]);
    VkSubmitInfo si0 = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cbs[0] };
    p_sub(q, 1, &si0, VK_NULL_HANDLE); p_idle(q);

    const int OPS = 80;
    VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT };
    VkImageCopy ic = { .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .extent = { W, H, 1 } };
    VkImageBlit ib = { .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .srcOffsets = {{0,0,0},{W,H,1}},
        .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .dstOffsets = {{0,0,0},{W,H,1}} };

    p_bcb(cbs[1], &bi);
    for (int i = 0; i < OPS; i++) {
        p_copy(cbs[1], imgs[i & 1], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, imgs[2 + ((i >> 1) & 1)], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ic);
        p_bar(cbs[1], VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    }
    p_ecb(cbs[1]);

    p_bcb(cbs[2], &bi);
    for (int i = 0; i < OPS; i++) {
        p_blit(cbs[2], imgs[i & 1], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, imgs[2 + ((i >> 1) & 1)], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ib, VK_FILTER_LINEAR);
        p_bar(cbs[2], VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    }
    p_ecb(cbs[2]);

    double copy_ms = 0, blit_ms = 0;
    VkSubmitInfo si1 = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cbs[1] };
    VkSubmitInfo si2 = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cbs[2] };
    p_sub(q, 1, &si1, VK_NULL_HANDLE); p_idle(q);
    for (int r = 0; r < 3; r++) { double t0 = now_ms(); p_sub(q, 1, &si1, VK_NULL_HANDLE); p_idle(q); copy_ms += now_ms() - t0; }
    p_sub(q, 1, &si2, VK_NULL_HANDLE); p_idle(q);
    for (int r = 0; r < 3; r++) { double t0 = now_ms(); p_sub(q, 1, &si2, VK_NULL_HANDLE); p_idle(q); blit_ms += now_ms() - t0; }

    printf("  %-10s img2048_B=%llu | copy80=%.2fms | blit80=%.2fms\n",
           tag, (unsigned long long)req_sz, copy_ms / 3.0, blit_ms / 3.0);

    p_fcb(dev, pool, 3, cbs);
    for (int i = 0; i < 4; i++) { p_di(dev, imgs[i], NULL); p_fm(dev, mems[i], NULL); }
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

    #define IL(n) PFN_##n p_##n = (PFN_##n)gipa(inst, #n)
    IL(vkEnumeratePhysicalDevices); IL(vkGetPhysicalDeviceMemoryProperties);
    IL(vkCreateDevice); IL(vkDestroyDevice); IL(vkGetDeviceProcAddr); IL(vkDestroyInstance);

    uint32_t cnt = 1; VkPhysicalDevice pd = VK_NULL_HANDLE;
    p_vkEnumeratePhysicalDevices(inst, &cnt, &pd);
    VkPhysicalDeviceMemoryProperties mp = {0};
    p_vkGetPhysicalDeviceMemoryProperties(pd, &mp);

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = 0, .queueCount = 1, .pQueuePriorities = &prio };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci };
    VkDevice dev = VK_NULL_HANDLE;
    if (p_vkCreateDevice(pd, &dci, NULL, &dev) != VK_SUCCESS) return 5;

    #define DL(n) PFN_##n p_##n = (PFN_##n)p_vkGetDeviceProcAddr(dev, #n)
    DL(vkGetDeviceQueue); DL(vkCreateCommandPool); DL(vkDestroyCommandPool);
    DL(vkAllocateCommandBuffers); DL(vkFreeCommandBuffers); DL(vkBeginCommandBuffer); DL(vkEndCommandBuffer);
    DL(vkCreateImage); DL(vkDestroyImage); DL(vkGetImageMemoryRequirements); DL(vkBindImageMemory);
    DL(vkCreateBuffer); DL(vkDestroyBuffer); DL(vkGetBufferMemoryRequirements); DL(vkBindBufferMemory);
    DL(vkAllocateMemory); DL(vkFreeMemory); DL(vkMapMemory); DL(vkUnmapMemory);
    DL(vkCmdPipelineBarrier); DL(vkCmdCopyBufferToImage); DL(vkCmdCopyImage); DL(vkCmdBlitImage);
    DL(vkQueueSubmit); DL(vkQueueWaitIdle);

    VkQueue q = VK_NULL_HANDLE; p_vkGetDeviceQueue(dev, 0, 0, &q);
    VkCommandPoolCreateInfo cpci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = 0 };
    VkCommandPool pool = VK_NULL_HANDLE; p_vkCreateCommandPool(dev, &cpci, NULL, &pool);

    VkBuffer stg = VK_NULL_HANDLE;
    VkBufferCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = (VkDeviceSize)W * H * 4,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
    p_vkCreateBuffer(dev, &bci, NULL, &stg);
    VkMemoryRequirements bmr = {0}; p_vkGetBufferMemoryRequirements(dev, stg, &bmr);
    VkMemoryAllocateInfo bmai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = bmr.size,
        .memoryTypeIndex = find_mem(&mp, bmr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) };
    VkDeviceMemory smem = VK_NULL_HANDLE; p_vkAllocateMemory(dev, &bmai, NULL, &smem);
    p_vkBindBufferMemory(dev, stg, smem, 0);
    uint8_t *ptr = NULL;
    p_vkMapMemory(dev, smem, 0, bmr.size, 0, (void **)&ptr);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        size_t o = ((size_t)y * W + x) * 4;
        ptr[o] = (uint8_t)((x >> 3) & 0xff); ptr[o+1] = (uint8_t)((y >> 3) & 0xff);
        ptr[o+2] = (uint8_t)(((x + y) >> 4) & 0xff); ptr[o+3] = 255;
    }
    p_vkUnmapMemory(dev, smem);

    run_mode("immut", dev, q, pool, &mp, stg, 0, p_vkCreateImage, p_vkDestroyImage, p_vkGetImageMemoryRequirements,
             p_vkAllocateMemory, p_vkFreeMemory, p_vkBindImageMemory, p_vkAllocateCommandBuffers, p_vkFreeCommandBuffers,
             p_vkBeginCommandBuffer, p_vkEndCommandBuffer, p_vkCmdPipelineBarrier, p_vkCmdCopyBufferToImage,
             p_vkCmdCopyImage, p_vkCmdBlitImage, p_vkQueueSubmit, p_vkQueueWaitIdle);
    run_mode("mut_nolist", dev, q, pool, &mp, stg, VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, p_vkCreateImage, p_vkDestroyImage, p_vkGetImageMemoryRequirements,
             p_vkAllocateMemory, p_vkFreeMemory, p_vkBindImageMemory, p_vkAllocateCommandBuffers, p_vkFreeCommandBuffers,
             p_vkBeginCommandBuffer, p_vkEndCommandBuffer, p_vkCmdPipelineBarrier, p_vkCmdCopyBufferToImage,
             p_vkCmdCopyImage, p_vkCmdBlitImage, p_vkQueueSubmit, p_vkQueueWaitIdle);

    p_vkDestroyBuffer(dev, stg, NULL); p_vkFreeMemory(dev, smem, NULL);
    p_vkDestroyCommandPool(dev, pool, NULL); p_vkDestroyDevice(dev, NULL); p_vkDestroyInstance(inst, NULL);
    return 0;
}
