#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include <hardware/hwvulkan.h>

typedef struct { uint32_t mode, taps, layerCount, seed; float invW, invH; } PC;
typedef struct { uint32_t w, h; const char *name; } Res;
typedef struct { const char *name; VkFormat fmt; uint32_t bw, bh, bpb; int kind; } TexDesc;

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
static uint64_t ts_diff(uint64_t a, uint64_t b, uint32_t bits) {
    if (bits >= 64) return b - a;
    uint64_t mask = (1ULL << bits) - 1ULL;
    return (b - a) & mask;
}

static double gpu_max_c(void) {
    int mx = -1, v; char p[64]; FILE *f;
    for (int z = 41; z <= 48; z++) {
        snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/temp", z);
        if ((f = fopen(p, "r"))) { if (fscanf(f, "%d", &v) == 1 && v > mx) mx = v; fclose(f); }
    }
    return mx > 0 ? mx / 1000.0 : -1.0;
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
            fprintf(stderr, "no gipa/HMI in %s\n", so_path); return 3;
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

    uint32_t qcnt = 0; p_vkGetPhysicalDeviceQueueFamilyProperties(pd, &qcnt, NULL);
    VkQueueFamilyProperties *qfp = calloc(qcnt, sizeof *qfp);
    p_vkGetPhysicalDeviceQueueFamilyProperties(pd, &qcnt, qfp);
    uint32_t qf = 0; for (uint32_t i = 0; i < qcnt; i++) if (qfp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { qf = i; break; }
    uint32_t ts_bits = qfp[qf].timestampValidBits;
    double ts_period = props.limits.timestampPeriod;
    int has_ts = (ts_bits > 0 && ts_period > 0.0);
    free(qfp);

    VkFormatProperties fp_d24;
    p_vkGetPhysicalDeviceFormatProperties(pd, VK_FORMAT_D24_UNORM_S8_UINT, &fp_d24);
    VkFormat depth_fmt = (fp_d24.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
                         ? VK_FORMAT_D24_UNORM_S8_UINT : VK_FORMAT_D32_SFLOAT;

    printf("=== %s ===\n", label);
    printf("DEV: %s | api=%u.%u.%u | ts_bits=%u period=%.2fns\n",
           props.deviceName, VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion),
           VK_VERSION_PATCH(props.apiVersion), ts_bits, ts_period);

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
    DL(vkGetDeviceQueue); DL(vkCreateCommandPool); DL(vkAllocateCommandBuffers);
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
    DL(vkCreateQueryPool); DL(vkDestroyQueryPool); DL(vkCmdResetQueryPool);
    DL(vkCmdWriteTimestamp); DL(vkGetQueryPoolResults);
    DL(vkCmdPipelineBarrier); DL(vkCmdCopyBufferToImage);
    DL(vkCmdBeginRenderPass); DL(vkCmdEndRenderPass); DL(vkCmdBindPipeline);
    DL(vkCmdBindDescriptorSets); DL(vkCmdPushConstants); DL(vkCmdSetViewport);
    DL(vkCmdSetScissor); DL(vkCmdDraw); DL(vkDeviceWaitIdle);
    DL(vkDestroyCommandPool); DL(vkDestroyDevice);

    VkQueue q; p_vkGetDeviceQueue(dev, qf, 0, &q);
    VkCommandPool cp;
    VkCommandPoolCreateInfo cpci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = qf };
    p_vkCreateCommandPool(dev, &cpci, NULL, &cp);
    VkCommandBuffer cbs[3];
    VkCommandBufferAllocateInfo cbai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cp, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 3 };
    p_vkAllocateCommandBuffers(dev, &cbai, cbs);
    VkCommandBuffer cb = cbs[0];
    VkFence fence;
    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    p_vkCreateFence(dev, &fci, NULL, &fence);
    VkQueryPool qp = VK_NULL_HANDLE;
    if (has_ts) {
        VkQueryPoolCreateInfo qpci = { .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 6 };
        p_vkCreateQueryPool(dev, &qpci, NULL, &qp);
    }

    // 5 texture formats x 32 array layers (1024x1024, 11 mips) -> 20 MB to 180 MB (busts L2/SLC)
    const uint32_t TW = 1024, MIPS = 11, LAYERS = 32;
    TexDesc tds[5] = {
        { "RGBA8",   VK_FORMAT_R8G8B8A8_UNORM,      1, 1,  4, 0 },
        { "BC1",     VK_FORMAT_BC1_RGB_UNORM_BLOCK, 4, 4,  8, 1 },
        { "BC3",     VK_FORMAT_BC3_UNORM_BLOCK,     4, 4, 16, 2 },
        { "ASTC4x4", VK_FORMAT_ASTC_4x4_UNORM_BLOCK,4, 4, 16, 3 },
        { "ASTC6x6", VK_FORMAT_ASTC_6x6_UNORM_BLOCK,6, 6, 16, 3 },
    };
    VkImage tex_img[5] = {0}; VkDeviceMemory tex_mem[5] = {0}; VkImageView tex_view[5] = {0};
    printf("VRAM_32L:");
    for (int k = 0; k < 5; k++) {
        VkFormatProperties fp; p_vkGetPhysicalDeviceFormatProperties(pd, tds[k].fmt, &fp);
        if (!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) { printf(" %s=UNSUP", tds[k].name); continue; }
        VkImageCreateInfo imci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = tds[k].fmt,
            .extent = { TW, TW, 1 }, .mipLevels = MIPS, .arrayLayers = LAYERS, .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED
        };
        if (p_vkCreateImage(dev, &imci, NULL, &tex_img[k]) != VK_SUCCESS) { printf(" %s=FAIL", tds[k].name); continue; }
        VkMemoryRequirements mr; p_vkGetImageMemoryRequirements(dev, tex_img[k], &mr);
        VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        p_vkAllocateMemory(dev, &mai, NULL, &tex_mem[k]);
        p_vkBindImageMemory(dev, tex_img[k], tex_mem[k], 0);
        printf(" %s=%.1fMB", tds[k].name, mr.size / (1024.0 * 1024.0));

        // 1-layer staging buffer copied to all 32 array layers
        size_t offsets[11], total = 0;
        for (uint32_t m = 0; m < MIPS; m++) {
            uint32_t w = (TW >> m) ? (TW >> m) : 1;
            offsets[m] = total;
            uint32_t bx = (w + tds[k].bw - 1) / tds[k].bw;
            uint32_t by = (w + tds[k].bh - 1) / tds[k].bh;
            size_t sz = (size_t)bx * by * tds[k].bpb;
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
            uint32_t bx = (w + tds[k].bw - 1) / tds[k].bw;
            uint32_t by = (w + tds[k].bh - 1) / tds[k].bh;
            uint8_t *p = dst + offsets[m];
            if (tds[k].kind == 0) {
                for (uint32_t y = 0; y < w; y++) for (uint32_t x = 0; x < w; x++) {
                    uint8_t c = (uint8_t)(((x ^ y) & 15) * 16);
                    p[0] = c; p[1] = (uint8_t)(255 - c); p[2] = (uint8_t)((x + y) & 255); p[3] = 255; p += 4;
                }
            } else if (tds[k].kind == 1) {
                for (uint32_t y = 0; y < by; y++) for (uint32_t x = 0; x < bx; x++) {
                    uint16_t c0 = 0xF800, c1 = 0x07E0; uint32_t idx = (x * 37u + y * 17u) ^ 0x55AA55AAu;
                    memcpy(p, &c0, 2); memcpy(p + 2, &c1, 2); memcpy(p + 4, &idx, 4); p += 8;
                }
            } else if (tds[k].kind == 2) {
                for (uint32_t y = 0; y < by; y++) for (uint32_t x = 0; x < bx; x++) {
                    p[0] = 255; p[1] = 0; p[2]=0x55; p[3]=0xAA; p[4]=0x33; p[5]=0xCC; p[6]=0x0F; p[7]=0xF0;
                    uint16_t c0 = 0xF800, c1 = 0x07E0; uint32_t idx = (x * 37u + y * 17u) ^ 0x55AA55AAu;
                    memcpy(p + 8, &c0, 2); memcpy(p + 10, &c1, 2); memcpy(p + 12, &idx, 4); p += 16;
                }
            } else {
                for (uint32_t y = 0; y < by; y++) for (uint32_t x = 0; x < bx; x++) {
                    p[0] = 0xFC; p[1] = 0xFD; memset(p + 2, 0xFF, 6);
                    uint16_t r = (uint16_t)(((x ^ y) & 15) * 4096), g = (uint16_t)(65535 - r), bl = (uint16_t)((x + y) * 257), a = 65535;
                    memcpy(p + 8, &r, 2); memcpy(p + 10, &g, 2); memcpy(p + 12, &bl, 2); memcpy(p + 14, &a, 2); p += 16;
                }
            }
        }
        p_vkUnmapMemory(dev, sm);

        VkBufferImageCopy *regs = calloc(MIPS * LAYERS, sizeof *regs);
        uint32_t ri = 0;
        for (uint32_t l = 0; l < LAYERS; l++) {
            for (uint32_t m = 0; m < MIPS; m++) {
                uint32_t w = (TW >> m) ? (TW >> m) : 1;
                regs[ri++] = (VkBufferImageCopy){ .bufferOffset = offsets[m], .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, m, l, 1 }, .imageExtent = { w, w, 1 } };
            }
        }
        VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
        p_vkBeginCommandBuffer(cb, &bi);
        VkImageMemoryBarrier bar = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = tex_img[k], .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, MIPS, 0, LAYERS },
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT
        };
        p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &bar);
        p_vkCmdCopyBufferToImage(cb, sb, tex_img[k], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ri, regs);
        bar.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; bar.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        bar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; bar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &bar);
        p_vkEndCommandBuffer(cb);
        VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
        p_vkResetFences(dev, 1, &fence); p_vkQueueSubmit(q, 1, &si, fence); p_vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);
        free(regs); p_vkDestroyBuffer(dev, sb, NULL); p_vkFreeMemory(dev, sm, NULL);

        VkImageViewCreateInfo ivci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = tex_img[k], .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY,
            .format = tds[k].fmt, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, MIPS, 0, LAYERS }
        };
        p_vkCreateImageView(dev, &ivci, NULL, &tex_view[k]);
    }
    printf("\n");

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

    // Descriptor sets:
    // 0..3: RGBA8 + AF(1,4,8,16)
    // 4..7: ASTC4x4 + AF(1,4,8,16)
    // 8..11: BC3 + AF(1,4,8,16)
    // 12: BC1 + AF8, 13: ASTC6x6 + AF8
    int ds_tex[14] = { 0,0,0,0, 3,3,3,3, 2,2,2,2, 1, 4 };
    int ds_smp[14] = { 0,1,2,3, 0,1,2,3, 0,1,2,3, 2, 2 };
    VkDescriptorSetLayoutBinding dslb = { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT };
    VkDescriptorSetLayout dsl;
    VkDescriptorSetLayoutCreateInfo dslci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &dslb };
    p_vkCreateDescriptorSetLayout(dev, &dslci, NULL, &dsl);
    VkDescriptorPoolSize dps = { .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 16 };
    VkDescriptorPool dpool;
    VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 16, .poolSizeCount = 1, .pPoolSizes = &dps };
    p_vkCreateDescriptorPool(dev, &dpci, NULL, &dpool);
    VkDescriptorSet dsets[14]; VkDescriptorSetLayout dsls[14];
    for (int i = 0; i < 14; i++) dsls[i] = dsl;
    VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dpool, .descriptorSetCount = 14, .pSetLayouts = dsls };
    p_vkAllocateDescriptorSets(dev, &dsai, dsets);
    for (int i = 0; i < 14; i++) {
        if (!tex_view[ds_tex[i]]) continue;
        VkDescriptorImageInfo dii = { .sampler = samps[ds_smp[i]], .imageView = tex_view[ds_tex[i]], .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet wds = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = dsets[i], .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &dii };
        p_vkUpdateDescriptorSets(dev, 1, &wds, 0, NULL);
    }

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

    VkShaderModule sv = load_spv(p_vkCreateShaderModule, dev, "reports/spv/fuzzy_v2.vert.spv");
    VkShaderModule sf = load_spv(p_vkCreateShaderModule, dev, "reports/spv/fuzzy_v2.frag.spv");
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

    // Create all 6 resolution framebuffers + 1 auxiliary 512x512 FB up front
    Res res_list[7] = {
        {1584,720,"720p"}, {1900,864,"864p"}, {2112,960,"960p"},
        {2376,1080,"1080p"}, {2640,1200,"1200p"}, {3168,1440,"1440p"}, {512,512,"aux"}
    };
    VkImage cimg[7], dimg[7]; VkDeviceMemory cmem[7], dmem[7]; VkImageView cv[7], dv[7]; VkFramebuffer fb[7];
    for (int r = 0; r < 7; r++) {
        uint32_t W = res_list[r].w, H = res_list[r].h;
        VkImageCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {W,H,1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT };
        p_vkCreateImage(dev, &ci, NULL, &cimg[r]);
        VkMemoryRequirements mr; p_vkGetImageMemoryRequirements(dev, cimg[r], &mr);
        VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        p_vkAllocateMemory(dev, &mai, NULL, &cmem[r]); p_vkBindImageMemory(dev, cimg[r], cmem[r], 0);
        VkImageViewCreateInfo ivci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = cimg[r], .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
        p_vkCreateImageView(dev, &ivci, NULL, &cv[r]);

        ci.format = depth_fmt; ci.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        p_vkCreateImage(dev, &ci, NULL, &dimg[r]);
        p_vkGetImageMemoryRequirements(dev, dimg[r], &mr);
        mai.allocationSize = mr.size; mai.memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        p_vkAllocateMemory(dev, &mai, NULL, &dmem[r]); p_vkBindImageMemory(dev, dimg[r], dmem[r], 0);
        ivci.image = dimg[r]; ivci.format = depth_fmt; ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        p_vkCreateImageView(dev, &ivci, NULL, &dv[r]);

        VkImageView fba[2] = { cv[r], dv[r] };
        VkFramebufferCreateInfo fbci = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp, .attachmentCount = 2, .pAttachments = fba, .width = W, .height = H, .layers = 1 };
        p_vkCreateFramebuffer(dev, &fbci, NULL, &fb[r]);
    }

    VkClearValue clrs[2] = { {.color={{0.1f,0.1f,0.1f,1.0f}}}, {.depthStencil={1.0f,0}} };
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };

    // Batched GPU-timestamped runner: 8 passes/submit, 4 measured submits (32 frames), 2 warmup submits
    #define RUN_GPU(OUT_GPU, OUT_WALL, R_IDX, PIPE, DSET, MODE, TAPS, LCNT, DRAWS) do { \
        uint32_t _W = res_list[R_IDX].w, _H = res_list[R_IDX].h; \
        VkViewport _vpt = { 0, 0, (float)_W, (float)_H, 0.0f, 1.0f }; \
        VkRect2D _sc = { {0,0}, {_W,_H} }; \
        const int _B = 8, _S = 4; \
        double _gsum = 0, _wsum = 0; \
        for (int _s = -2; _s < _S; _s++) { \
            double _t0 = now_ms(); \
            p_vkBeginCommandBuffer(cb, &bi); \
            if (has_ts) { p_vkCmdResetQueryPool(cb, qp, 0, 2); p_vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qp, 0); } \
            VkRenderPassBeginInfo _rpbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = fb[R_IDX], .renderArea = _sc, .clearValueCount = 2, .pClearValues = clrs }; \
            for (int _b = 0; _b < _B; _b++) { \
                p_vkCmdBeginRenderPass(cb, &_rpbi, VK_SUBPASS_CONTENTS_INLINE); \
                p_vkCmdSetViewport(cb, 0, 1, &_vpt); p_vkCmdSetScissor(cb, 0, 1, &_sc); \
                p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, (PIPE)); \
                p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &(DSET), 0, NULL); \
                for (int _d = 0; _d < (DRAWS); _d++) { \
                    PC _pc = { (MODE), (TAPS), (LCNT), (uint32_t)(_b * 7 + _d), 1.0f/(float)_W, 1.0f/(float)_H }; \
                    p_vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PC), &_pc); \
                    p_vkCmdDraw(cb, 3, 1, 0, 0); \
                } \
                p_vkCmdEndRenderPass(cb); \
            } \
            if (has_ts) p_vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 1); \
            p_vkEndCommandBuffer(cb); \
            p_vkResetFences(dev, 1, &fence); p_vkQueueSubmit(q, 1, &si, fence); \
            p_vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX); \
            double _dt = now_ms() - _t0; \
            if (_s >= 0) { \
                _wsum += _dt; \
                if (has_ts) { \
                    uint64_t _ts[2] = {0,0}; \
                    p_vkGetQueryPoolResults(dev, qp, 0, 2, sizeof _ts, _ts, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT); \
                    _gsum += (double)ts_diff(_ts[0], _ts[1], ts_bits) * ts_period / 1e6; \
                } \
            } \
        } \
        OUT_GPU = has_ts ? (_gsum / (double)(_S * _B)) : -1.0; \
        OUT_WALL = _wsum / (double)(_S * _B); \
    } while (0)

    int fast = (argc >= 4 && strcmp(argv[3], "--fast") == 0);
    double g_pre = gpu_max_c();
    double warm_ms = fast ? 400.0 : 1500.0;
    { double w0 = now_ms(), g, w; while (now_ms() - w0 < warm_ms) { RUN_GPU(g, w, 5, pipes[0], dsets[6], 0u, 4u, 32u, 2); } }

    double c_start_g, c_start_w, c_end_g, c_end_w;
    RUN_GPU(c_start_g, c_start_w, 5, pipes[0], dsets[6], 0u, 4u, 32u, 2);

    printf("RES_GPU(ASTC4x4_32L):");
    for (int r = (fast ? 1 : 0); r < (fast ? 4 : 6); r++) {
        double g, w; RUN_GPU(g, w, r, pipes[0], dsets[6], 0u, 4u, 32u, 2);
        printf(" %s=%.2fms", res_list[r].name, has_ts ? g : w);
    }
    printf("\n");
    if (!fast) {

    // 2. Texture compression: L2-hot (1 layer) vs DRAM-streaming (32 layers) at 864p + AF8
    int tc_ds[5] = { 2, 12, 10, 6, 13 };
    const char *tc_nm[5] = { "RGBA8", "BC1", "BC3", "ASTC4x4", "ASTC6x6" };
    printf("TEX_L2_1L@864p(AF8): ");
    for (int k = 0; k < 5; k++) {
        double g = -1, w = -1;
        if (tex_view[ds_tex[tc_ds[k]]]) RUN_GPU(g, w, 1, pipes[0], dsets[tc_ds[k]], 0u, 4u, 1u, 3);
        printf(" %s=%.2fms", tc_nm[k], has_ts ? g : w);
    }
    printf("\nTEX_DRAM_32L@864p(AF8):");
    for (int k = 0; k < 5; k++) {
        double g = -1, w = -1;
        if (tex_view[ds_tex[tc_ds[k]]]) RUN_GPU(g, w, 1, pipes[0], dsets[tc_ds[k]], 0u, 4u, 32u, 3);
        printf(" %s=%.2fms", tc_nm[k], has_ts ? g : w);
    }
    printf("\n");

    // 3. Anisotropic Filtering (1x/4x/8x/16x) on 32L DRAM ASTC4x4 vs BC3 at 864p
    const char *af_nm[4] = { "1x", "4x", "8x", "16x" };
    printf("AF_ASTC4x4_32L@864p:");
    for (int a = 0; a < 4; a++) { double g, w; RUN_GPU(g, w, 1, pipes[0], dsets[4 + a], 0u, 1u, 32u, 3); printf(" %s=%.2fms", af_nm[a], has_ts ? g : w); }
    printf("\nAF_BC3_32L@864p:    ");
    for (int a = 0; a < 4; a++) { double g, w; RUN_GPU(g, w, 1, pipes[0], dsets[8 + a], 0u, 1u, 32u, 3); printf(" %s=%.2fms", af_nm[a], has_ts ? g : w); }
    printf("\n");

    // 4. Shadow filter taps (1/4/9/16) & Alpha overdraw (1/2/4/8) at 864p
    uint32_t tc[4] = {1, 4, 9, 16};
    printf("SHADOW_TAPS@864p:");
    for (int t = 0; t < 4; t++) { double g, w; RUN_GPU(g, w, 1, pipes[0], dsets[6], 0u, tc[t], 32u, 1); printf(" %ut=%.2fms", tc[t], has_ts ? g : w); }
    int ov[4] = {1, 2, 4, 8};
    printf("\nOVERDRAW@864p:   ");
    for (int o = 0; o < 4; o++) { double g, w; RUN_GPU(g, w, 1, pipes[2], dsets[6], 1u, 0u, 32u, ov[o]); printf(" %dx=%.2fms", ov[o], has_ts ? g : w); }
    printf("\n");

    }
    // 5. Realistic com.thegwchr.fuzzy frame: 24 render passes, 3 queue submits, 1200/2000/3000 draws at 864p
    int dcounts[3] = { 1200, 2000, 3000 };
    for (int di = 0; di < 3; di++) {
        int total_draws = dcounts[di];
        int per_pass = total_draws / 24;
        double cpu_sum = 0, gpu_sum = 0, wall_sum = 0;
        const int NFR = 12;
        for (int f = -3; f < NFR; f++) {
            double t0 = now_ms();
            p_vkResetFences(dev, 1, &fence);
            for (int s = 0; s < 3; s++) {
                p_vkBeginCommandBuffer(cbs[s], &bi);
                if (has_ts) { p_vkCmdResetQueryPool(cbs[s], qp, s * 2, 2); p_vkCmdWriteTimestamp(cbs[s], VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qp, s * 2); }
                for (int p = 0; p < 8; p++) {
                    int is_aux = (p < 3);
                    int ridx = is_aux ? 6 : 1;
                    uint32_t W = res_list[ridx].w, H = res_list[ridx].h;
                    VkRect2D full = { {0,0}, {W,H} };
                    VkViewport vpt = { 0, 0, (float)W, (float)H, 0.0f, 1.0f };
                    VkRenderPassBeginInfo rpbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = fb[ridx], .renderArea = full, .clearValueCount = 2, .pClearValues = clrs };
                    p_vkCmdBeginRenderPass(cbs[s], &rpbi, VK_SUBPASS_CONTENTS_INLINE);
                    p_vkCmdSetViewport(cbs[s], 0, 1, &vpt);
                    for (int d = 0; d < per_pass; d++) {
                        uint32_t sw = is_aux ? 96 : 160, sh = is_aux ? 96 : 120;
                        int32_t sx = (int32_t)(((d * 73u + p * 41u) % (W - sw)));
                        int32_t sy = (int32_t)(((d * 59u + s * 37u) % (H - sh)));
                        VkRect2D sc = { {sx, sy}, {sw, sh} };
                        p_vkCmdSetScissor(cbs[s], 0, 1, &sc);
                        p_vkCmdBindPipeline(cbs[s], VK_PIPELINE_BIND_POINT_GRAPHICS, pipes[d & 1]);
                        VkDescriptorSet ds_cur = (d & 1) ? dsets[6] : dsets[13];
                        p_vkCmdBindDescriptorSets(cbs[s], VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &ds_cur, 0, NULL);
                        PC pc = { 2u, 1u, 32u, (uint32_t)(s * 100 + p * 10 + d), 1.0f/(float)W, 1.0f/(float)H };
                        p_vkCmdPushConstants(cbs[s], pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PC), &pc);
                        p_vkCmdDraw(cbs[s], 3, 1, 0, 0);
                    }
                    p_vkCmdEndRenderPass(cbs[s]);
                }
                if (has_ts) p_vkCmdWriteTimestamp(cbs[s], VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, s * 2 + 1);
                p_vkEndCommandBuffer(cbs[s]);
                VkSubmitInfo ssi = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cbs[s] };
                p_vkQueueSubmit(q, 1, &ssi, (s == 2) ? fence : VK_NULL_HANDLE);
            }
            double t1 = now_ms();
            p_vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);
            double t2 = now_ms();
            if (f >= 0) {
                cpu_sum += (t1 - t0);
                wall_sum += (t2 - t0);
                if (has_ts) {
                    uint64_t ts[6] = {0};
                    p_vkGetQueryPoolResults(dev, qp, 0, 6, sizeof ts, ts, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
                    for (int s = 0; s < 3; s++) gpu_sum += (double)ts_diff(ts[s*2], ts[s*2+1], ts_bits) * ts_period / 1e6;
                }
            }
        }
        printf("GTA_24P_3SUB[%d_draws]: cpu_rec_sub=%.2fms gpu=%.2fms wall=%.2fms\n",
               total_draws, cpu_sum/NFR, has_ts ? gpu_sum/NFR : -1.0, wall_sum/NFR);
    }

    RUN_GPU(c_end_g, c_end_w, 5, pipes[0], dsets[6], 0u, 4u, 32u, 2);
    printf("CANARY_1440p: start=%.2fms end=%.2fms drift=%.1f%% | gpu_temp=%.1f->%.1fC\n",
           c_start_g, c_end_g, (c_start_g > 0) ? ((c_end_g - c_start_g) / c_start_g * 100.0) : 0.0, g_pre, gpu_max_c());

    p_vkDeviceWaitIdle(dev);
    for (int r = 0; r < 7; r++) {
        p_vkDestroyFramebuffer(dev, fb[r], NULL);
        p_vkDestroyImageView(dev, cv[r], NULL); p_vkDestroyImageView(dev, dv[r], NULL);
        p_vkDestroyImage(dev, cimg[r], NULL); p_vkDestroyImage(dev, dimg[r], NULL);
        p_vkFreeMemory(dev, cmem[r], NULL); p_vkFreeMemory(dev, dmem[r], NULL);
    }
    if (qp) p_vkDestroyQueryPool(dev, qp, NULL);
    for (int i = 0; i < 3; i++) p_vkDestroyPipeline(dev, pipes[i], NULL);
    p_vkDestroyShaderModule(dev, sv, NULL); p_vkDestroyShaderModule(dev, sf, NULL);
    p_vkDestroyPipelineLayout(dev, pl, NULL); p_vkDestroyRenderPass(dev, rp, NULL);
    p_vkDestroyDescriptorPool(dev, dpool, NULL); p_vkDestroyDescriptorSetLayout(dev, dsl, NULL);
    for (int i = 0; i < 4; i++) p_vkDestroySampler(dev, samps[i], NULL);
    for (int k = 0; k < 5; k++) { if (tex_view[k]) p_vkDestroyImageView(dev, tex_view[k], NULL); if (tex_img[k]) p_vkDestroyImage(dev, tex_img[k], NULL); if (tex_mem[k]) p_vkFreeMemory(dev, tex_mem[k], NULL); }
    p_vkDestroyFence(dev, fence, NULL); p_vkDestroyCommandPool(dev, cp, NULL);
    p_vkDestroyDevice(dev, NULL); p_vkDestroyInstance(inst, NULL);
    return 0;
}
