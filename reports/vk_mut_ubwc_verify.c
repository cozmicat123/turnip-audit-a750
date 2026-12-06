#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include <hardware/hwvulkan.h>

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
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL); if (!lib) return 2;
    hwvulkan_module_t *mod = (hwvulkan_module_t *)dlsym(lib, HAL_MODULE_INFO_SYM_AS_STR);
    hwvulkan_device_t *hwdev = NULL;
    if (!mod || mod->common.methods->open(&mod->common, HWVULKAN_DEVICE_0, (hw_device_t **)&hwdev) != 0) return 3;
    PFN_vkGetInstanceProcAddr gipa = hwdev->GetInstanceProcAddr;
    PFN_vkCreateInstance p_ci = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_4 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkInstance inst = 0; p_ci(&ici, NULL, &inst);
    #define IL(n) PFN_##n p_##n = (PFN_##n)gipa(inst, #n)
    IL(vkEnumeratePhysicalDevices); IL(vkGetPhysicalDeviceMemoryProperties);
    IL(vkCreateDevice); IL(vkGetDeviceProcAddr);
    uint32_t cnt = 1; VkPhysicalDevice pd = 0; p_vkEnumeratePhysicalDevices(inst, &cnt, &pd);
    VkPhysicalDeviceMemoryProperties mp = {0}; p_vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &prio };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci };
    VkDevice dev = 0; p_vkCreateDevice(pd, &dci, NULL, &dev);
    #define DL(n) PFN_##n p_##n = (PFN_##n)p_vkGetDeviceProcAddr(dev, #n)
    DL(vkGetDeviceQueue); DL(vkCreateCommandPool); DL(vkAllocateCommandBuffers); DL(vkResetCommandBuffer);
    DL(vkBeginCommandBuffer); DL(vkEndCommandBuffer); DL(vkCreateImage); DL(vkGetImageMemoryRequirements);
    DL(vkBindImageMemory); DL(vkCreateImageView); DL(vkDestroyImageView); DL(vkCreateSampler);
    DL(vkCreateBuffer); DL(vkGetBufferMemoryRequirements); DL(vkBindBufferMemory);
    DL(vkAllocateMemory); DL(vkMapMemory); DL(vkCreateShaderModule);
    DL(vkCreateDescriptorSetLayout); DL(vkCreateDescriptorPool); DL(vkAllocateDescriptorSets);
    DL(vkUpdateDescriptorSets); DL(vkCreatePipelineLayout); DL(vkCreateComputePipelines);
    DL(vkCmdPipelineBarrier); DL(vkCmdCopyBufferToImage); DL(vkCmdBlitImage);
    DL(vkCmdBindPipeline); DL(vkCmdBindDescriptorSets); DL(vkCmdDispatch); DL(vkQueueSubmit); DL(vkQueueWaitIdle);

    VkQueue q = 0; p_vkGetDeviceQueue(dev, 0, 0, &q);
    VkCommandPoolCreateInfo cpci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT };
    VkCommandPool pool = 0; p_vkCreateCommandPool(dev, &cpci, NULL, &pool);
    VkCommandBuffer cb = 0;
    VkCommandBufferAllocateInfo cbai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .commandBufferCount = 1 };
    p_vkAllocateCommandBuffers(dev, &cbai, &cb);

    VkImage srcImg = 0, mutImg = 0; VkDeviceMemory srcMem = 0, mutMem = 0;
    VkImageCreateInfo iinfo = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {256, 256, 1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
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
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT };
    p_vkCreateBuffer(dev, &bci, NULL, &stg); p_vkCreateBuffer(dev, &bci, NULL, &outBuf);
    p_vkGetBufferMemoryRequirements(dev, stg, &mr);
    mai.allocationSize = mr.size; mai.memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    p_vkAllocateMemory(dev, &mai, NULL, &stgMem); p_vkBindBufferMemory(dev, stg, stgMem, 0);
    p_vkAllocateMemory(dev, &mai, NULL, &outMem); p_vkBindBufferMemory(dev, outBuf, outMem, 0);

    uint32_t *srcPx = NULL, *outPx = NULL;
    p_vkMapMemory(dev, stgMem, 0, mr.size, 0, (void**)&srcPx);
    p_vkMapMemory(dev, outMem, 0, mr.size, 0, (void**)&outPx);
    /* 16x16 flat color tiles -> 100% UBWC-compressible */
    for (uint32_t y = 0; y < 256; y++) for (uint32_t x = 0; x < 256; x++) {
        uint32_t tx = x >> 4, ty = y >> 4;
        uint32_t r = (tx * 13 + 17) & 0xff, g = (ty * 29 + 41) & 0xff, bl = ((tx + ty) * 7 + 93) & 0xff;
        srcPx[y*256+x] = r | (g << 8) | (bl << 16) | (0xccu << 24);
    }

    VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    VkSampler samp = 0; p_vkCreateSampler(dev, &sci, NULL, &samp);
    VkDescriptorSetLayoutBinding dbs[2] = {
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL }
    };
    VkDescriptorSetLayoutCreateInfo dslci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = dbs };
    VkDescriptorSetLayout dsl = 0; p_vkCreateDescriptorSetLayout(dev, &dslci, NULL, &dsl);
    VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
    VkPipelineLayout pl = 0; p_vkCreatePipelineLayout(dev, &plci, NULL, &pl);
    VkShaderModule sm[3] = {
        load_spv(p_vkCreateShaderModule, dev, "reports/spv/mut_f4.comp.spv"),
        load_spv(p_vkCreateShaderModule, dev, "reports/spv/mut_u32.comp.spv"),
        load_spv(p_vkCreateShaderModule, dev, "reports/spv/mut_u16x2.comp.spv")
    };
    VkComputePipelineCreateInfo cmpci[3] = {
        { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm[0], .pName = "main" }, .layout = pl },
        { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm[1], .pName = "main" }, .layout = pl },
        { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm[2], .pName = "main" }, .layout = pl }
    };
    VkPipeline cp[3] = {0}; p_vkCreateComputePipelines(dev, 0, 3, cmpci, NULL, cp);
    VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 } };
    VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 2, .poolSizeCount = 2, .pPoolSizes = ps };
    VkDescriptorPool dp = 0; p_vkCreateDescriptorPool(dev, &dpci, NULL, &dp);
    VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
    VkDescriptorSet ds = 0; p_vkAllocateDescriptorSets(dev, &dsai, &ds);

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
    p_vkQueueSubmit(q, 1, &si, 0); p_vkQueueWaitIdle(q);

    VkFormat fmts[4] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R32_UINT, VK_FORMAT_R16G16_UINT };
    int pidx[4] = { 0, 0, 1, 2 };
    const char *fnames[4] = { "RGBA8", "BGRA8", "R32U", "R16G16U" };
    printf("  compressible_tile_alias_err:");
    for (int f = 0; f < 4; f++) {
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
        p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp[pidx[f]]);
        p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
        p_vkCmdDispatch(cb, 32, 32, 1);
        p_vkEndCommandBuffer(cb);
        p_vkQueueSubmit(q, 1, &si, 0); p_vkQueueWaitIdle(q);
        int bad = 0; uint32_t first_got = 0, first_exp = 0;
        for (int k = 0; k < 256*256; k++) {
            uint32_t exp = srcPx[k];
            if (f == 1) exp = (exp & 0xff00ff00u) | ((exp & 0xffu) << 16) | ((exp >> 16) & 0xffu);
            if (outPx[k] != exp) { if (!bad) { first_got = outPx[k]; first_exp = exp; } bad++; }
        }
        printf(" %s=%d/65536", fnames[f], bad);
        if (bad) printf("(0x%08x!=0x%08x)", first_got, first_exp);
        p_vkDestroyImageView(dev, iv, NULL);
    }
    printf("\n");
    return 0;
}
