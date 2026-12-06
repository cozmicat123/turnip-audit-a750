#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include <hardware/hwvulkan.h>

static double now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}
static uint32_t find_mem(const VkPhysicalDeviceMemoryProperties *mp, uint32_t bits, VkMemoryPropertyFlags req) {
    for (uint32_t i = 0; i < mp->memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp->memoryTypes[i].propertyFlags & req) == req) return i;
    for (uint32_t i = 0; i < mp->memoryTypeCount; i++) if (bits & (1u << i)) return i;
    return 0;
}
static VkShaderModule load_spv(PFN_vkCreateShaderModule fn, VkDevice dev, const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return VK_NULL_HANDLE;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void *buf = malloc(n); fread(buf, 1, n, f); fclose(f);
    VkShaderModuleCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n, .pCode = buf };
    VkShaderModule m = VK_NULL_HANDLE; fn(dev, &ci, NULL, &m); free(buf); return m;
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
    VkInstance inst = VK_NULL_HANDLE; if (p_ci(&ici, NULL, &inst) != VK_SUCCESS) return 4;

    #define IL(n) PFN_##n p_##n = (PFN_##n)gipa(inst, #n)
    IL(vkEnumeratePhysicalDevices); IL(vkGetPhysicalDeviceMemoryProperties);
    IL(vkCreateDevice); IL(vkDestroyDevice); IL(vkGetDeviceProcAddr); IL(vkDestroyInstance);
    uint32_t cnt = 1; VkPhysicalDevice pd = VK_NULL_HANDLE; p_vkEnumeratePhysicalDevices(inst, &cnt, &pd);
    VkPhysicalDeviceMemoryProperties mp = {0}; p_vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = 0, .queueCount = 1, .pQueuePriorities = &prio };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci };
    VkDevice dev = VK_NULL_HANDLE; if (p_vkCreateDevice(pd, &dci, NULL, &dev) != VK_SUCCESS) return 5;

    #define DL(n) PFN_##n p_##n = (PFN_##n)p_vkGetDeviceProcAddr(dev, #n)
    DL(vkGetDeviceQueue); DL(vkCreateCommandPool); DL(vkDestroyCommandPool);
    DL(vkAllocateCommandBuffers); DL(vkResetCommandBuffer); DL(vkBeginCommandBuffer); DL(vkEndCommandBuffer);
    DL(vkCreateImage); DL(vkDestroyImage); DL(vkGetImageMemoryRequirements); DL(vkBindImageMemory);
    DL(vkCreateImageView); DL(vkDestroyImageView); DL(vkCreateSampler); DL(vkDestroySampler);
    DL(vkCreateBuffer); DL(vkDestroyBuffer); DL(vkGetBufferMemoryRequirements); DL(vkBindBufferMemory);
    DL(vkAllocateMemory); DL(vkFreeMemory); DL(vkMapMemory); DL(vkUnmapMemory);
    DL(vkCreateShaderModule); DL(vkDestroyShaderModule);
    DL(vkCreateDescriptorSetLayout); DL(vkDestroyDescriptorSetLayout);
    DL(vkCreateDescriptorPool); DL(vkDestroyDescriptorPool); DL(vkAllocateDescriptorSets); DL(vkUpdateDescriptorSets);
    DL(vkCreatePipelineLayout); DL(vkDestroyPipelineLayout);
    DL(vkCreateComputePipelines); DL(vkCreateGraphicsPipelines); DL(vkDestroyPipeline);
    DL(vkCreateRenderPass); DL(vkDestroyRenderPass);
    DL(vkCmdPipelineBarrier); DL(vkCmdCopyBufferToImage); DL(vkCmdBlitImage);
    DL(vkCmdBindPipeline); DL(vkCmdBindDescriptorSets); DL(vkCmdDispatch);
    DL(vkQueueSubmit); DL(vkQueueWaitIdle);

    VkQueue q = VK_NULL_HANDLE; p_vkGetDeviceQueue(dev, 0, 0, &q);
    VkCommandPoolCreateInfo cpci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = 0 };
    VkCommandPool pool = VK_NULL_HANDLE; p_vkCreateCommandPool(dev, &cpci, NULL, &pool);
    VkCommandBuffer cb = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo cbai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    p_vkAllocateCommandBuffers(dev, &cbai, &cb);

    /* === TEST A: Mutable UBWC Format Aliasing Correctness (256x256) === */
    VkImage srcImg = 0, mutImg = 0; VkDeviceMemory srcMem = 0, mutMem = 0;
    VkImageCreateInfo iinfo = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {256, 256, 1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
    p_vkCreateImage(dev, &iinfo, NULL, &srcImg);
    VkMemoryRequirements mr = {0}; p_vkGetImageMemoryRequirements(dev, srcImg, &mr);
    VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
        .memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
    p_vkAllocateMemory(dev, &mai, NULL, &srcMem); p_vkBindImageMemory(dev, srcImg, srcMem, 0);

    iinfo.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    p_vkCreateImage(dev, &iinfo, NULL, &mutImg);
    p_vkGetImageMemoryRequirements(dev, mutImg, &mr);
    mai.allocationSize = mr.size; mai.memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    p_vkAllocateMemory(dev, &mai, NULL, &mutMem); p_vkBindImageMemory(dev, mutImg, mutMem, 0);

    VkBuffer stg = 0, outBuf = 0; VkDeviceMemory stgMem = 0, outMem = 0;
    VkBufferCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 256*256*4,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
    p_vkCreateBuffer(dev, &bci, NULL, &stg); p_vkCreateBuffer(dev, &bci, NULL, &outBuf);
    p_vkGetBufferMemoryRequirements(dev, stg, &mr);
    mai.allocationSize = mr.size; mai.memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    p_vkAllocateMemory(dev, &mai, NULL, &stgMem); p_vkBindBufferMemory(dev, stg, stgMem, 0);
    p_vkAllocateMemory(dev, &mai, NULL, &outMem); p_vkBindBufferMemory(dev, outBuf, outMem, 0);

    uint32_t *srcPx = NULL, *outPx = NULL;
    p_vkMapMemory(dev, stgMem, 0, mr.size, 0, (void**)&srcPx);
    p_vkMapMemory(dev, outMem, 0, mr.size, 0, (void**)&outPx);
    for (uint32_t y = 0; y < 256; y++) for (uint32_t x = 0; x < 256; x++)
        srcPx[y*256+x] = x | (y << 8) | (((x ^ y) & 0xff) << 16) | (0xccu << 24);

    VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    VkSampler samp = 0; p_vkCreateSampler(dev, &sci, NULL, &samp);

    VkDescriptorSetLayoutBinding dbs[2] = {
        { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT },
        { .binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT },
    };
    VkDescriptorSetLayoutCreateInfo dslci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = dbs };
    VkDescriptorSetLayout dsl = 0; p_vkCreateDescriptorSetLayout(dev, &dslci, NULL, &dsl);
    VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
    VkPipelineLayout pl = 0; p_vkCreatePipelineLayout(dev, &plci, NULL, &pl);

    VkShaderModule sm_u32 = load_spv(p_vkCreateShaderModule, dev, "reports/spv/mut_u32.comp.spv");
    VkShaderModule sm_f4  = load_spv(p_vkCreateShaderModule, dev, "reports/spv/mut_f4.comp.spv");
    VkComputePipelineCreateInfo cp_ci[2] = {
        { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm_u32, .pName = "main" }, .layout = pl },
        { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm_f4,  .pName = "main" }, .layout = pl }
    };
    VkPipeline cp_mut[2] = {0}; p_vkCreateComputePipelines(dev, VK_NULL_HANDLE, 2, cp_ci, NULL, cp_mut);

    VkDescriptorPoolSize ps[3] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4 }, { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2 }
    };
    VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 4, .poolSizeCount = 3, .pPoolSizes = ps };
    VkDescriptorPool dp = 0; p_vkCreateDescriptorPool(dev, &dpci, NULL, &dp);
    VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
    VkDescriptorSet ds = 0; p_vkAllocateDescriptorSets(dev, &dsai, &ds);

    /* Upload srcImg -> blit to mutImg (populates UBWC if enabled) -> transition mutImg to SHADER_READ_ONLY */
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    p_vkBeginCommandBuffer(cb, &bi);
    VkImageMemoryBarrier b[2] = {
        { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = srcImg, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} },
        { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = mutImg, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} }
    };
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 2, b);
    VkBufferImageCopy bic = { .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, .imageExtent = {256,256,1} };
    p_vkCmdCopyBufferToImage(cb, stg, srcImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
    b[0].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; b[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; b[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b[0]);
    VkImageBlit ib = { .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, .srcOffsets = {{0,0,0},{256,256,1}},
                       .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, .dstOffsets = {{0,0,0},{256,256,1}} };
    p_vkCmdBlitImage(cb, srcImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, mutImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ib, VK_FILTER_NEAREST);
    b[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; b[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    b[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; b[1].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &b[1]);
    p_vkEndCommandBuffer(cb);
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
    p_vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE); p_vkQueueWaitIdle(q);

    VkFormat fmts[3] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R32_UINT };
    const char *fnames[3] = { "RGBA8", "BGRA8", "R32U" };
    printf("  mut_alias_err:");
    for (int f = 0; f < 3; f++) {
        VkImageViewCreateInfo ivci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = mutImg,
            .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmts[f], .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
        VkImageView iv = 0; p_vkCreateImageView(dev, &ivci, NULL, &iv);
        VkDescriptorImageInfo dii = { .sampler = samp, .imageView = iv, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkDescriptorBufferInfo dbi = { .buffer = outBuf, .offset = 0, .range = 256*256*4 };
        VkWriteDescriptorSet w[2] = {
            { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &dii },
            { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &dbi }
        };
        p_vkUpdateDescriptorSets(dev, 2, w, 0, NULL);
        memset(outPx, 0, 256*256*4);
        p_vkResetCommandBuffer(cb, 0); p_vkBeginCommandBuffer(cb, &bi);
        p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, f == 2 ? cp_mut[0] : cp_mut[1]);
        p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
        p_vkCmdDispatch(cb, 32, 32, 1);
        p_vkEndCommandBuffer(cb);
        p_vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE); p_vkQueueWaitIdle(q);
        int bad = 0;
        for (int k = 0; k < 256*256; k++) {
            uint32_t exp = srcPx[k];
            if (f == 1) exp = (exp & 0xff00ff00u) | ((exp & 0xffu) << 16) | ((exp >> 16) & 0xffu);
            if (outPx[k] != exp) bad++;
        }
        printf(" %s=%d/65536", fnames[f], bad);
        p_vkDestroyImageView(dev, iv, NULL);
    }
    printf("\n");

    /* === TEST B: 2D-Array Image Compute Write (38c71656 / be1c9063) === */
    VkImage arrImg = 0; VkDeviceMemory arrMem = 0;
    VkImageCreateInfo aci = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {256, 256, 1}, .mipLevels = 1, .arrayLayers = 32,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
    p_vkCreateImage(dev, &aci, NULL, &arrImg);
    p_vkGetImageMemoryRequirements(dev, arrImg, &mr);
    uint64_t arr_sz = mr.size;
    mai.allocationSize = mr.size; mai.memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    p_vkAllocateMemory(dev, &mai, NULL, &arrMem); p_vkBindImageMemory(dev, arrImg, arrMem, 0);
    VkImageViewCreateInfo aivci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = arrImg,
        .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY, .format = VK_FORMAT_R8G8B8A8_UNORM,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,32} };
    VkImageView aiv = 0; p_vkCreateImageView(dev, &aivci, NULL, &aiv);

    VkDescriptorSetLayoutBinding ab = { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT };
    VkDescriptorSetLayoutCreateInfo adslci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &ab };
    VkDescriptorSetLayout adsl = 0; p_vkCreateDescriptorSetLayout(dev, &adslci, NULL, &adsl);
    VkPipelineLayoutCreateInfo aplci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &adsl };
    VkPipelineLayout apl = 0; p_vkCreatePipelineLayout(dev, &aplci, NULL, &apl);
    VkShaderModule sm_arr = load_spv(p_vkCreateShaderModule, dev, "reports/spv/cs_arr.comp.spv");
    VkComputePipelineCreateInfo acp_ci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm_arr, .pName = "main" }, .layout = apl };
    VkPipeline acp = 0; p_vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &acp_ci, NULL, &acp);
    VkDescriptorSetAllocateInfo adsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &adsl };
    VkDescriptorSet ads = 0; p_vkAllocateDescriptorSets(dev, &adsai, &ads);
    VkDescriptorImageInfo adii = { .imageView = aiv, .imageLayout = VK_IMAGE_LAYOUT_GENERAL };
    VkWriteDescriptorSet aw = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ads, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &adii };
    p_vkUpdateDescriptorSets(dev, 1, &aw, 0, NULL);

    VkCommandBufferBeginInfo sbi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT };
    p_vkResetCommandBuffer(cb, 0); p_vkBeginCommandBuffer(cb, &sbi);
    VkImageMemoryBarrier ab0 = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = arrImg, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,32} };
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &ab0);
    p_vkEndCommandBuffer(cb); p_vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE); p_vkQueueWaitIdle(q);

    p_vkResetCommandBuffer(cb, 0); p_vkBeginCommandBuffer(cb, &sbi);
    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, acp);
    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, apl, 0, 1, &ads, 0, NULL);
    VkMemoryBarrier cmb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT };
    for (int i = 0; i < 40; i++) {
        p_vkCmdDispatch(cb, 32, 32, 32);
        p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &cmb, 0, NULL, 0, NULL);
    }
    p_vkEndCommandBuffer(cb);
    p_vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE); p_vkQueueWaitIdle(q);
    double cs_ms = 0;
    for (int r = 0; r < 3; r++) { double t0 = now_ms(); p_vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE); p_vkQueueWaitIdle(q); cs_ms += now_ms() - t0; }
    printf("  cs_arr256x32   size=%llu | 40dispatches=%.2fms\n", (unsigned long long)arr_sz, cs_ms / 3.0);

    /* === TEST C: vkCmdBindPipeline CPU Recording (2cf3bd78 ~9KB copy removal) === */
    VkAttachmentDescription att = { .format = VK_FORMAT_R8G8B8A8_UNORM, .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference aref = { .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sp = { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &aref };
    VkRenderPassCreateInfo rpci = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &att, .subpassCount = 1, .pSubpasses = &sp };
    VkRenderPass rp = 0; p_vkCreateRenderPass(dev, &rpci, NULL, &rp);
    VkShaderModule sm_v = load_spv(p_vkCreateShaderModule, dev, "reports/spv/tri.vert.spv");
    VkShaderModule sm_f = load_spv(p_vkCreateShaderModule, dev, "reports/spv/tri.frag.spv");
    VkPipelineShaderStageCreateInfo stgs[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = sm_v, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = sm_f, .pName = "main" }
    };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkViewport vp = { 0, 0, 256, 256, 0, 1 }; VkRect2D sc = { {0,0}, {256,256} };
    VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &vp, .scissorCount = 1, .pScissors = &sc };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba0 = { .colorWriteMask = 0xF }, cba1 = { .colorWriteMask = 0x7 };
    VkPipelineColorBlendStateCreateInfo cbs0 = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba0 };
    VkPipelineColorBlendStateCreateInfo cbs1 = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba1 };
    VkPipelineLayoutCreateInfo gplci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    VkPipelineLayout gpl = 0; p_vkCreatePipelineLayout(dev, &gplci, NULL, &gpl);
    VkGraphicsPipelineCreateInfo gpci[2] = {
        { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stgs, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cbs0, .layout = gpl, .renderPass = rp },
        { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stgs, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cbs1, .layout = gpl, .renderPass = rp }
    };
    VkPipeline gp[2] = {0}; p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 2, gpci, NULL, gp);

    const int NB = 20000;
    double bind_ms = 0;
    for (int r = 0; r < 5; r++) {
        p_vkResetCommandBuffer(cb, 0); p_vkBeginCommandBuffer(cb, &bi);
        double t0 = now_ms();
        for (int i = 0; i < NB; i++) p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp[i & 1]);
        double dt = now_ms() - t0;
        p_vkEndCommandBuffer(cb);
        if (r >= 1) bind_ms += dt;
    }
    printf("  gfx_bind_20k   total=%.2fms (%.0fns/bind)\n", bind_ms / 4.0, (bind_ms / 4.0) * 1e6 / NB);
    return 0;
}
