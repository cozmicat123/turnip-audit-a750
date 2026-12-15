#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include <hardware/hwvulkan.h>

typedef struct { uint32_t mode, taps; float invW, invH; } PC;

static double now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}
static uint32_t find_mem(const VkPhysicalDeviceMemoryProperties *mp, uint32_t bits, VkMemoryPropertyFlags req) {
    for (uint32_t i = 0; i < mp->memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp->memoryTypes[i].propertyFlags & req) == req) return i;
    for (uint32_t i = 0; i < mp->memoryTypeCount; i++)
        if (bits & (1u << i)) return i;
    return 0;
}
static VkShaderModule load_spv(PFN_vkCreateShaderModule fn, VkDevice dev, const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return VK_NULL_HANDLE;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void *buf = malloc(n); if (!buf || fread(buf, 1, n, f) != (size_t)n) { fclose(f); free(buf); return VK_NULL_HANDLE; }
    fclose(f);
    VkShaderModuleCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = (size_t)n, .pCode = buf };
    VkShaderModule m = VK_NULL_HANDLE; fn(dev, &ci, NULL, &m); free(buf); return m;
}
static void read_thermals(const char *tag) {
    int gmax = -1, cmax = -1, skin = -1, batt = -1, v = -1, cur = -1;
    char p[96]; FILE *f; int val;
    for (int z = 41; z <= 48; z++) { snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/temp", z); if ((f = fopen(p, "r"))) { if (fscanf(f, "%d", &val) == 1 && val > gmax) gmax = val; fclose(f); } }
    for (int z = 10; z <= 13; z++) { snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/temp", z); if ((f = fopen(p, "r"))) { if (fscanf(f, "%d", &val) == 1 && val > cmax) cmax = val; fclose(f); } }
    if ((f = fopen("/sys/class/thermal/thermal_zone63/temp", "r"))) { fscanf(f, "%d", &skin); fclose(f); }
    if ((f = fopen("/sys/class/thermal/thermal_zone107/temp", "r"))) { fscanf(f, "%d", &batt); fclose(f); }
    if ((f = fopen("/sys/class/power_supply/battery/voltage_now", "r"))) { fscanf(f, "%d", &v); fclose(f); }
    if ((f = fopen("/sys/class/power_supply/battery/current_now", "r"))) { fscanf(f, "%d", &cur); fclose(f); }
    printf("THERM[%s]: gpu_max=%.1fC cpu_max=%.1fC skin=%.1fC batt=%.1fC v=%.3fV cur=%dmA\n",
           tag, gmax/1000.0, cmax/1000.0, skin/1000.0, batt/1000.0, v/1e6, cur);
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s <label> <lib.so>\n", argv[0]); return 1; }
    const char *label = argv[1], *so_path = argv[2];
    void *lib = dlopen(so_path, RTLD_NOW | RTLD_LOCAL);
    if (!lib) { fprintf(stderr, "dlopen(%s): %s\n", so_path, dlerror()); return 2; }

    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
    hwvulkan_device_t *hwdev = NULL;
    if (!gipa) {
        hwvulkan_module_t *mod = (hwvulkan_module_t *)dlsym(lib, HAL_MODULE_INFO_SYM_AS_STR);
        if (!mod || mod->common.methods->open(&mod->common, HWVULKAN_DEVICE_0, (hw_device_t **)&hwdev) != 0) {
            fprintf(stderr, "no gipa or HMI in %s\n", so_path); return 3;
        }
        gipa = hwdev->GetInstanceProcAddr;
    }

    PFN_vkCreateInstance p_vkCreateInstance = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkInstance inst = VK_NULL_HANDLE;
    if (p_vkCreateInstance(&ici, NULL, &inst) != VK_SUCCESS) { fprintf(stderr, "vkCreateInstance fail\n"); return 4; }

    #define IL(n) PFN_##n p_##n = (PFN_##n)gipa(inst, #n)
    IL(vkEnumeratePhysicalDevices); IL(vkGetPhysicalDeviceProperties); IL(vkGetPhysicalDeviceFeatures);
    IL(vkGetPhysicalDeviceMemoryProperties); IL(vkGetPhysicalDeviceQueueFamilyProperties);
    IL(vkGetPhysicalDeviceFormatProperties); IL(vkCreateDevice); IL(vkGetDeviceProcAddr); IL(vkDestroyInstance);

    uint32_t cnt = 1; VkPhysicalDevice pd = VK_NULL_HANDLE;
    p_vkEnumeratePhysicalDevices(inst, &cnt, &pd);
    VkPhysicalDeviceProperties props; p_vkGetPhysicalDeviceProperties(pd, &props);
    VkPhysicalDeviceFeatures feats; p_vkGetPhysicalDeviceFeatures(pd, &feats);
    VkPhysicalDeviceMemoryProperties mp; p_vkGetPhysicalDeviceMemoryProperties(pd, &mp);

    VkFormatProperties fp_astc, fp_bc1, fp_d24;
    p_vkGetPhysicalDeviceFormatProperties(pd, VK_FORMAT_ASTC_4x4_UNORM_BLOCK, &fp_astc);
    p_vkGetPhysicalDeviceFormatProperties(pd, VK_FORMAT_BC1_RGB_UNORM_BLOCK, &fp_bc1);
    p_vkGetPhysicalDeviceFormatProperties(pd, VK_FORMAT_D24_UNORM_S8_UINT, &fp_d24);
    VkFormat depth_fmt = (fp_d24.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
                         ? VK_FORMAT_D24_UNORM_S8_UINT : VK_FORMAT_D32_SFLOAT;

    printf("=== %s ===\n", label);
    printf("DEV: %s | api=%u.%u.%u | AF=%u(max=%.0f) | ASTC_LDR=%u(opt=0x%x) | BC=%u(opt=0x%x)\n",
           props.deviceName, VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion),
           VK_VERSION_PATCH(props.apiVersion), feats.samplerAnisotropy, props.limits.maxSamplerAnisotropy,
           feats.textureCompressionASTC_LDR, fp_astc.optimalTilingFeatures,
           feats.textureCompressionBC, fp_bc1.optimalTilingFeatures);

    uint32_t qcnt = 0; p_vkGetPhysicalDeviceQueueFamilyProperties(pd, &qcnt, NULL);
    VkQueueFamilyProperties *qfp = calloc(qcnt, sizeof *qfp);
    p_vkGetPhysicalDeviceQueueFamilyProperties(pd, &qcnt, qfp);
    uint32_t qf = 0; for (uint32_t i = 0; i < qcnt; i++) if (qfp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { qf = i; break; }
    free(qfp);

    float qprio = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = qf, .queueCount = 1, .pQueuePriorities = &qprio };
    VkPhysicalDeviceFeatures en = { 0 };
    en.samplerAnisotropy = feats.samplerAnisotropy;
    en.textureCompressionASTC_LDR = feats.textureCompressionASTC_LDR;
    en.textureCompressionBC = feats.textureCompressionBC;
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .pEnabledFeatures = &en };
    VkDevice dev = VK_NULL_HANDLE;
    if (p_vkCreateDevice(pd, &dci, NULL, &dev) != VK_SUCCESS) { fprintf(stderr, "vkCreateDevice fail\n"); return 5; }

    #define DL(n) PFN_##n p_##n = (PFN_##n)p_vkGetDeviceProcAddr(dev, #n)
    DL(vkGetDeviceQueue); DL(vkCreateCommandPool); DL(vkAllocateCommandBuffers); DL(vkResetCommandPool);
    DL(vkBeginCommandBuffer); DL(vkEndCommandBuffer); DL(vkQueueSubmit); DL(vkCreateFence);
    DL(vkWaitForFences); DL(vkResetFences); DL(vkDestroyFence); DL(vkCreateBuffer);
    DL(vkGetBufferMemoryRequirements); DL(vkAllocateMemory); DL(vkBindBufferMemory);
    DL(vkMapMemory); DL(vkUnmapMemory); DL(vkDestroyBuffer); DL(vkFreeMemory);
    DL(vkCreateImage); DL(vkGetImageMemoryRequirements); DL(vkBindImageMemory);
    DL(vkCreateImageView); DL(vkDestroyImageView); DL(vkDestroyImage);
    DL(vkCreateSampler); DL(vkDestroySampler); DL(vkCreateRenderPass); DL(vkDestroyRenderPass);
    DL(vkCreateFramebuffer); DL(vkDestroyFramebuffer); DL(vkCreateShaderModule); DL(vkDestroyShaderModule);
    DL(vkCreateDescriptorSetLayout); DL(vkDestroyDescriptorSetLayout);
    DL(vkCreatePipelineLayout); DL(vkDestroyPipelineLayout);
    DL(vkCreateDescriptorPool); DL(vkDestroyDescriptorPool);
    DL(vkAllocateDescriptorSets); DL(vkUpdateDescriptorSets);
    DL(vkCreateGraphicsPipelines); DL(vkDestroyPipeline);
    DL(vkCmdPipelineBarrier); DL(vkCmdCopyBufferToImage); DL(vkCmdBlitImage);
    DL(vkCmdBeginRenderPass); DL(vkCmdEndRenderPass); DL(vkCmdBindPipeline);
    DL(vkCmdBindDescriptorSets); DL(vkCmdPushConstants); DL(vkCmdSetViewport);
    DL(vkCmdSetScissor); DL(vkCmdDraw); DL(vkDeviceWaitIdle);
    DL(vkDestroyCommandPool); DL(vkDestroyDevice);

    VkQueue q; p_vkGetDeviceQueue(dev, qf, 0, &q);
    VkCommandPool cp;
    VkCommandPoolCreateInfo cpci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = qf };
    p_vkCreateCommandPool(dev, &cpci, NULL, &cp);
    VkCommandBuffer cb;
    VkCommandBufferAllocateInfo cbai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cp, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    p_vkAllocateCommandBuffers(dev, &cbai, &cb);
    VkFence fence;
    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    p_vkCreateFence(dev, &fci, NULL, &fence);

    // Helper: create & upload 1024x1024 mipmapped texture (kind: 0=RGBA8, 1=BC1, 2=ASTC_4x4)
    VkImage tex_img[3] = {0}; VkDeviceMemory tex_mem[3] = {0}; VkImageView tex_view[3] = {0};
    VkFormat tex_fmts[3] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_BC1_RGB_UNORM_BLOCK, VK_FORMAT_ASTC_4x4_UNORM_BLOCK };
    const char *tex_names[3] = { "RGBA8", "BC1", "ASTC4x4" };
    const uint32_t TW = 1024, MIPS = 11;

    for (int k = 0; k < 3; k++) {
        VkImageCreateInfo imci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = tex_fmts[k],
            .extent = { TW, TW, 1 }, .mipLevels = MIPS, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED
        };
        if (p_vkCreateImage(dev, &imci, NULL, &tex_img[k]) != VK_SUCCESS) { printf("tex %s create fail\n", tex_names[k]); continue; }
        VkMemoryRequirements mr; p_vkGetImageMemoryRequirements(dev, tex_img[k], &mr);
        VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        p_vkAllocateMemory(dev, &mai, NULL, &tex_mem[k]);
        p_vkBindImageMemory(dev, tex_img[k], tex_mem[k], 0);
        printf("TEX_MEM[%s]: %llu B (mips=%u)\n", tex_names[k], (unsigned long long)mr.size, MIPS);

        // Compute total staging bytes across all 11 mips (16-byte aligned per mip)
        size_t offsets[11], total = 0;
        for (uint32_t m = 0; m < MIPS; m++) {
            uint32_t w = (TW >> m) ? (TW >> m) : 1;
            offsets[m] = total;
            size_t sz = (k == 0) ? (size_t)w * w * 4 : ((size_t)((w + 3)/4) * ((w + 3)/4) * (k == 1 ? 8 : 16));
            total += (sz + 15) & ~(size_t)15;
        }
        VkBuffer sb; VkDeviceMemory sm;
        VkBufferCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = total, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT };
        p_vkCreateBuffer(dev, &bci, NULL, &sb);
        VkMemoryRequirements bmr; p_vkGetBufferMemoryRequirements(dev, sb, &bmr);
        VkMemoryAllocateInfo bmai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = bmr.size, .memoryTypeIndex = find_mem(&mp, bmr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) };
        p_vkAllocateMemory(dev, &bmai, NULL, &sm); p_vkBindBufferMemory(dev, sb, sm, 0);
        uint8_t *dst = NULL; p_vkMapMemory(dev, sm, 0, total, 0, (void **)&dst);
        for (uint32_t m = 0; m < MIPS; m++) {
            uint32_t w = (TW >> m) ? (TW >> m) : 1;
            uint8_t *p = dst + offsets[m];
            if (k == 0) {
                for (uint32_t y = 0; y < w; y++) for (uint32_t x = 0; x < w; x++) {
                    uint8_t c = (uint8_t)(((x ^ y) & 15) * 16);
                    p[0] = c; p[1] = (uint8_t)(255 - c); p[2] = (uint8_t)((x + y) & 255); p[3] = 255; p += 4;
                }
            } else if (k == 1) {
                uint32_t b = (w + 3) / 4;
                for (uint32_t by = 0; by < b; by++) for (uint32_t bx = 0; bx < b; bx++) {
                    uint16_t c0 = 0xF800, c1 = 0x07E0;
                    uint32_t idx = ((bx * 37u + by * 17u) ^ 0x55AA55AAu);
                    memcpy(p, &c0, 2); memcpy(p + 2, &c1, 2); memcpy(p + 4, &idx, 4); p += 8;
                }
            } else {
                uint32_t b = (w + 3) / 4;
                for (uint32_t by = 0; by < b; by++) for (uint32_t bx = 0; bx < b; bx++) {
                    // Valid ASTC LDR void-extent block (Khronos spec C.2.23)
                    p[0] = 0xFC; p[1] = 0xFD; memset(p + 2, 0xFF, 6);
                    uint16_t r = (uint16_t)(((bx ^ by) & 15) * 4096), g = (uint16_t)(65535 - r), bl = (uint16_t)((bx + by) * 257), a = 65535;
                    memcpy(p + 8, &r, 2); memcpy(p + 10, &g, 2); memcpy(p + 12, &bl, 2); memcpy(p + 14, &a, 2); p += 16;
                }
            }
        }
        p_vkUnmapMemory(dev, sm);

        VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
        p_vkBeginCommandBuffer(cb, &bi);
        VkImageMemoryBarrier bar = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = tex_img[k], .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, MIPS, 0, 1 },
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT
        };
        p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &bar);
        VkBufferImageCopy regs[11];
        for (uint32_t m = 0; m < MIPS; m++) {
            uint32_t w = (TW >> m) ? (TW >> m) : 1;
            regs[m] = (VkBufferImageCopy){ .bufferOffset = offsets[m], .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, m, 0, 1 }, .imageExtent = { w, w, 1 } };
        }
        p_vkCmdCopyBufferToImage(cb, sb, tex_img[k], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, MIPS, regs);
        bar.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; bar.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        bar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; bar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &bar);
        p_vkEndCommandBuffer(cb);
        VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
        p_vkResetFences(dev, 1, &fence); p_vkQueueSubmit(q, 1, &si, fence); p_vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);
        p_vkDestroyBuffer(dev, sb, NULL); p_vkFreeMemory(dev, sm, NULL);

        VkImageViewCreateInfo ivci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = tex_img[k], .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = tex_fmts[k], .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, MIPS, 0, 1 }
        };
        p_vkCreateImageView(dev, &ivci, NULL, &tex_view[k]);
    }

    // Samplers: AF 1x, 4x, 8x, 16x
    float af_vals[4] = { 1.0f, 4.0f, 8.0f, 16.0f };
    VkSampler samps[4];
    for (int i = 0; i < 4; i++) {
        VkSamplerCreateInfo sci = {
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
            .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR, .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT, .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
            .anisotropyEnable = (i > 0 && feats.samplerAnisotropy) ? VK_TRUE : VK_FALSE,
            .maxAnisotropy = af_vals[i], .maxLod = (float)MIPS
        };
        p_vkCreateSampler(dev, &sci, NULL, &samps[i]);
    }

    // Descriptor sets: [0..3] = RGBA8+AF(1,4,8,16), [4] = BC1+AF8, [5] = ASTC4x4+AF8
    VkDescriptorSetLayoutBinding dslb = { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT };
    VkDescriptorSetLayout dsl;
    VkDescriptorSetLayoutCreateInfo dslci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &dslb };
    p_vkCreateDescriptorSetLayout(dev, &dslci, NULL, &dsl);
    VkDescriptorPoolSize dps = { .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 8 };
    VkDescriptorPool dpool;
    VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 8, .poolSizeCount = 1, .pPoolSizes = &dps };
    p_vkCreateDescriptorPool(dev, &dpci, NULL, &dpool);
    VkDescriptorSet dsets[6]; VkDescriptorSetLayout dsls[6] = { dsl, dsl, dsl, dsl, dsl, dsl };
    VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dpool, .descriptorSetCount = 6, .pSetLayouts = dsls };
    p_vkAllocateDescriptorSets(dev, &dsai, dsets);
    for (int i = 0; i < 6; i++) {
        int tk = (i < 4) ? 0 : (i == 4 ? 1 : 2);
        int sk = (i < 4) ? i : 2;
        if (!tex_view[tk]) continue;
        VkDescriptorImageInfo dii = { .sampler = samps[sk], .imageView = tex_view[tk], .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet wds = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = dsets[i], .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &dii };
        p_vkUpdateDescriptorSets(dev, 1, &wds, 0, NULL);
    }

    // RenderPass (RGBA8 color + Depth)
    VkAttachmentDescription atts[2] = {
        { .format = VK_FORMAT_R8G8B8A8_UNORM, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL },
        { .format = depth_fmt, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL }
    };
    VkAttachmentReference cref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL }, dref = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription subp = { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &cref, .pDepthStencilAttachment = &dref };
    VkRenderPass rp;
    VkRenderPassCreateInfo rpci = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 2, .pAttachments = atts, .subpassCount = 1, .pSubpasses = &subp };
    p_vkCreateRenderPass(dev, &rpci, NULL, &rp);

    VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT, .offset = 0, .size = sizeof(PC) };
    VkPipelineLayout pl;
    VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
    p_vkCreatePipelineLayout(dev, &plci, NULL, &pl);

    VkShaderModule sv = load_spv(p_vkCreateShaderModule, dev, "reports/spv/fuzzy_full.vert.spv");
    VkShaderModule sf = load_spv(p_vkCreateShaderModule, dev, "reports/spv/fuzzy_scene.frag.spv");
    if (!sv || !sf) { fprintf(stderr, "shader load fail\n"); return 6; }

    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = sv, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = sf, .pName = "main" }
    };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vp = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineDepthStencilStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .depthTestEnable = VK_TRUE, .depthWriteEnable = VK_TRUE, .depthCompareOp = VK_COMPARE_OP_ALWAYS };
    VkPipelineColorBlendAttachmentState cba_op = { .colorWriteMask = 0xF };
    VkPipelineColorBlendAttachmentState cba_bl = { .blendEnable = VK_TRUE, .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA, .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .colorBlendOp = VK_BLEND_OP_ADD, .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE, .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO, .alphaBlendOp = VK_BLEND_OP_ADD, .colorWriteMask = 0xF };
    VkPipelineColorBlendStateCreateInfo cb_op = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba_op };
    VkPipelineColorBlendStateCreateInfo cb_bl = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba_bl };
    VkDynamicState dyns[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyn = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = dyns };

    VkGraphicsPipelineCreateInfo gpcis[3];
    for (int i = 0; i < 3; i++) {
        gpcis[i] = (VkGraphicsPipelineCreateInfo){
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages,
            .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp,
            .pRasterizationState = &rs, .pMultisampleState = &ms, .pDepthStencilState = &ds,
            .pColorBlendState = (i == 2) ? &cb_bl : &cb_op, .pDynamicState = &dyn, .layout = pl, .renderPass = rp
        };
    }
    VkPipeline pipes[3];
    if (p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 3, gpcis, NULL, pipes) != VK_SUCCESS) { fprintf(stderr, "pipeline fail\n"); return 7; }

    // Helper block to run N frames at WxH
    typedef struct { uint32_t w, h; const char *name; } Res;
    Res res_list[6] = { {1584,720,"720p"}, {1900,864,"864p"}, {2112,960,"960p"}, {2376,1080,"1080p"}, {2640,1200,"1200p"}, {3168,1440,"1440p"} };

    read_thermals("pre");

    // 1. Resolution scaling across all 6 menu resolutions (4-tap lighting/shadow + AF 8x + RGBA8)
    for (int r = 0; r < 6; r++) {
        uint32_t W = res_list[r].w, H = res_list[r].h;
        VkImage cimg, dimg; VkDeviceMemory cmem, dmem; VkImageView cv, dv; VkFramebuffer fb;
        VkImageCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {W,H,1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT };
        p_vkCreateImage(dev, &ci, NULL, &cimg);
        VkMemoryRequirements mr; p_vkGetImageMemoryRequirements(dev, cimg, &mr);
        VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        p_vkAllocateMemory(dev, &mai, NULL, &cmem); p_vkBindImageMemory(dev, cimg, cmem, 0);
        VkImageViewCreateInfo ivci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = cimg, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
        p_vkCreateImageView(dev, &ivci, NULL, &cv);

        ci.format = depth_fmt; ci.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        p_vkCreateImage(dev, &ci, NULL, &dimg);
        p_vkGetImageMemoryRequirements(dev, dimg, &mr);
        mai.allocationSize = mr.size; mai.memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        p_vkAllocateMemory(dev, &mai, NULL, &dmem); p_vkBindImageMemory(dev, dimg, dmem, 0);
        ivci.image = dimg; ivci.format = depth_fmt; ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        p_vkCreateImageView(dev, &ivci, NULL, &dv);

        VkImageView fba[2] = { cv, dv };
        VkFramebufferCreateInfo fbci = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp, .attachmentCount = 2, .pAttachments = fba, .width = W, .height = H, .layers = 1 };
        p_vkCreateFramebuffer(dev, &fbci, NULL, &fb);

        VkClearValue clrs[2] = { {.color={{0.1f,0.1f,0.1f,1.0f}}}, {.depthStencil={1.0f,0}} };
        VkViewport vpt = { 0, 0, (float)W, (float)H, 0.0f, 1.0f };
        VkRect2D sc = { {0,0}, {W,H} };
        VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };

        // 4-pass batched runner (keeps GPU saturated so KGSL does not downclock mid-test)
        #undef RUN_PASS
        #define RUN_PASS(OUT_MS, PIPE, DSET, MODE, TAPS, DRAWS, NFRAMES) do { \
            const int _B = 4, _S = ((NFRAMES) + 3) / 4; \
            double t0 = 0; \
            for (int f = -2; f < _S; f++) { \
                if (f == 0) t0 = now_ms(); \
                p_vkBeginCommandBuffer(cb, &bi); \
                VkRenderPassBeginInfo rpbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = fb, .renderArea = sc, .clearValueCount = 2, .pClearValues = clrs }; \
                for (int b = 0; b < _B; b++) { \
                    p_vkCmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE); \
                    p_vkCmdSetViewport(cb, 0, 1, &vpt); p_vkCmdSetScissor(cb, 0, 1, &sc); \
                    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, (PIPE)); \
                    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &(DSET), 0, NULL); \
                    PC pc = { (MODE), (TAPS), 1.0f/(float)W, 1.0f/(float)H }; \
                    for (int d = 0; d < (DRAWS); d++) { \
                        if ((MODE) == 1u) pc.taps = (uint32_t)d; \
                        p_vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PC), &pc); \
                        p_vkCmdDraw(cb, 3, 1, 0, 0); \
                    } \
                    p_vkCmdEndRenderPass(cb); \
                } \
                p_vkEndCommandBuffer(cb); \
                p_vkResetFences(dev, 1, &fence); p_vkQueueSubmit(q, 1, &si, fence); \
                p_vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX); \
            } \
            OUT_MS = (now_ms() - t0) / (double)(_S * _B); \
        } while (0)

        double ms = 0;
        if (r == 0) { double w0 = now_ms(), dm = 0; while (now_ms() - w0 < 600.0) { RUN_PASS(dm, pipes[0], dsets[2], 0u, 4u, 2, 16); } }
        RUN_PASS(ms, pipes[0], dsets[2], 0u, 4u, 2, 16);
        printf("RES[%s %ux%u]: %.2f ms/frame\n", res_list[r].name, W, H, ms);

        // At 1900x864 (daily driver sweet spot), run AF, Shadow taps, Overdraw, and Texture Compression tests
        if (r == 1) {
            double af_ms[4];
            for (int a = 0; a < 4; a++) RUN_PASS(af_ms[a], pipes[0], dsets[a], 0u, 1u, 3, 16);
            printf("AF@864p: 1x=%.2fms 4x=%.2fms 8x=%.2fms 16x=%.2fms\n", af_ms[0], af_ms[1], af_ms[2], af_ms[3]);

            double tap_ms[4]; uint32_t tc[4] = {1, 4, 9, 16};
            for (int t = 0; t < 4; t++) RUN_PASS(tap_ms[t], pipes[0], dsets[2], 0u, tc[t], 1, 16);
            printf("SHADOW_TAPS@864p: 1t=%.2fms 4t=%.2fms 9t=%.2fms 16t=%.2fms\n", tap_ms[0], tap_ms[1], tap_ms[2], tap_ms[3]);

            double ov_ms[3]; int ovc[3] = {1, 4, 8};
            for (int o = 0; o < 3; o++) RUN_PASS(ov_ms[o], pipes[2], dsets[2], 1u, 0u, ovc[o], 16);
            printf("OVERDRAW@864p(alpha): 1x=%.2fms 4x=%.2fms 8x=%.2fms\n", ov_ms[0], ov_ms[1], ov_ms[2]);

            double tx_ms[3] = {-1,-1,-1}; int dsi[3] = {2, 4, 5};
            for (int k = 0; k < 3; k++) if (tex_view[k]) RUN_PASS(tx_ms[k], pipes[0], dsets[dsi[k]], 0u, 4u, 3, 16);
            printf("TEX_COMP@864p(AF8): RGBA8=%.2fms BC1=%.2fms ASTC4x4=%.2fms\n", tx_ms[0], tx_ms[1], tx_ms[2]);
        }

        p_vkDestroyFramebuffer(dev, fb, NULL);
        p_vkDestroyImageView(dev, cv, NULL); p_vkDestroyImageView(dev, dv, NULL);
        p_vkDestroyImage(dev, cimg, NULL); p_vkDestroyImage(dev, dimg, NULL);
        p_vkFreeMemory(dev, cmem, NULL); p_vkFreeMemory(dev, dmem, NULL);
    }

    // 2. 2,000-draw-call CPU record + GPU submit test (64x64 viewport isolates draw overhead)
    {
        uint32_t W = 64, H = 64;
        VkImage cimg, dimg; VkDeviceMemory cmem, dmem; VkImageView cv, dv; VkFramebuffer fb;
        VkImageCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {W,H,1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT };
        p_vkCreateImage(dev, &ci, NULL, &cimg);
        VkMemoryRequirements mr; p_vkGetImageMemoryRequirements(dev, cimg, &mr);
        VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        p_vkAllocateMemory(dev, &mai, NULL, &cmem); p_vkBindImageMemory(dev, cimg, cmem, 0);
        VkImageViewCreateInfo ivci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = cimg, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
        p_vkCreateImageView(dev, &ivci, NULL, &cv);
        ci.format = depth_fmt; ci.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        p_vkCreateImage(dev, &ci, NULL, &dimg);
        p_vkGetImageMemoryRequirements(dev, dimg, &mr);
        mai.allocationSize = mr.size; mai.memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        p_vkAllocateMemory(dev, &mai, NULL, &dmem); p_vkBindImageMemory(dev, dimg, dmem, 0);
        ivci.image = dimg; ivci.format = depth_fmt; ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        p_vkCreateImageView(dev, &ivci, NULL, &dv);
        VkImageView fba[2] = { cv, dv };
        VkFramebufferCreateInfo fbci = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp, .attachmentCount = 2, .pAttachments = fba, .width = W, .height = H, .layers = 1 };
        p_vkCreateFramebuffer(dev, &fbci, NULL, &fb);

        VkClearValue clrs[2] = { {.color={{0,0,0,1}}}, {.depthStencil={1.0f,0}} };
        VkViewport vpt = { 0, 0, 64, 64, 0, 1 }; VkRect2D sc = { {0,0}, {64,64} };
        VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
        double rec_sum = 0, wait_sum = 0;
        for (int f = -4; f < 20; f++) {
            double t0 = now_ms();
            p_vkBeginCommandBuffer(cb, &bi);
            VkRenderPassBeginInfo rpbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = fb, .renderArea = sc, .clearValueCount = 2, .pClearValues = clrs };
            p_vkCmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
            p_vkCmdSetViewport(cb, 0, 1, &vpt); p_vkCmdSetScissor(cb, 0, 1, &sc);
            for (int d = 0; d < 2000; d++) {
                p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes[d & 1]);
                p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &dsets[2], 0, NULL);
                PC pc = { 0u, 1u, 1.0f/64.0f, 1.0f/64.0f };
                p_vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PC), &pc);
                p_vkCmdDraw(cb, 3, 1, 0, 0);
            }
            p_vkCmdEndRenderPass(cb); p_vkEndCommandBuffer(cb);
            double t1 = now_ms();
            p_vkResetFences(dev, 1, &fence); p_vkQueueSubmit(q, 1, &si, fence);
            p_vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);
            double t2 = now_ms();
            if (f >= 0) { rec_sum += (t1 - t0); wait_sum += (t2 - t1); }
        }
        printf("DRAWS_2000: cpu_record=%.2fms submit_wait=%.2fms total=%.2fms\n", rec_sum/20.0, wait_sum/20.0, (rec_sum+wait_sum)/20.0);
        p_vkDestroyFramebuffer(dev, fb, NULL);
        p_vkDestroyImageView(dev, cv, NULL); p_vkDestroyImageView(dev, dv, NULL);
        p_vkDestroyImage(dev, cimg, NULL); p_vkDestroyImage(dev, dimg, NULL);
        p_vkFreeMemory(dev, cmem, NULL); p_vkFreeMemory(dev, dmem, NULL);
    }

    read_thermals("post");
    p_vkDeviceWaitIdle(dev);
    for (int i = 0; i < 3; i++) p_vkDestroyPipeline(dev, pipes[i], NULL);
    p_vkDestroyShaderModule(dev, sv, NULL); p_vkDestroyShaderModule(dev, sf, NULL);
    p_vkDestroyPipelineLayout(dev, pl, NULL); p_vkDestroyRenderPass(dev, rp, NULL);
    p_vkDestroyDescriptorPool(dev, dpool, NULL); p_vkDestroyDescriptorSetLayout(dev, dsl, NULL);
    for (int i = 0; i < 4; i++) p_vkDestroySampler(dev, samps[i], NULL);
    for (int k = 0; k < 3; k++) { if (tex_view[k]) p_vkDestroyImageView(dev, tex_view[k], NULL); if (tex_img[k]) p_vkDestroyImage(dev, tex_img[k], NULL); if (tex_mem[k]) p_vkFreeMemory(dev, tex_mem[k], NULL); }
    p_vkDestroyFence(dev, fence, NULL); p_vkDestroyCommandPool(dev, cp, NULL);
    p_vkDestroyDevice(dev, NULL); p_vkDestroyInstance(inst, NULL);
    return 0;
}
