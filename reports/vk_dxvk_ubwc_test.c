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
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void *buf = malloc(n); fread(buf, 1, n, f); fclose(f);
    VkShaderModuleCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n, .pCode = buf };
    VkShaderModule m = 0; fn(dev, &ci, NULL, &m); free(buf); return m;
}
static uint64_t probe_sz(PFN_vkCreateImage p_ci, PFN_vkGetImageMemoryRequirements p_mr, PFN_vkDestroyImage p_di,
                         VkDevice dev, VkFormat base, VkImageCreateFlags flags, const VkFormat *lst, uint32_t n) {
    VkImageFormatListCreateInfo fl = { .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, .viewFormatCount = n, .pViewFormats = lst };
    VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = n ? &fl : NULL, .flags = flags,
        .imageType = VK_IMAGE_TYPE_2D, .format = base, .extent = {1024, 1024, 1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
    VkImage img = 0; if (p_ci(dev, &ici, NULL, &img) != VK_SUCCESS) return 0;
    VkMemoryRequirements mr = {0}; p_mr(dev, img, &mr); p_di(dev, img, NULL); return mr.size;
}
static uint32_t fnv1a(const uint32_t *p, int n) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}

int main(int argc, char **argv) {
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL); if (!lib) return 2;
    hwvulkan_module_t *mod = (hwvulkan_module_t *)dlsym(lib, HAL_MODULE_INFO_SYM_AS_STR);
    hwvulkan_device_t *hwdev = NULL;
    if (!mod || mod->common.methods->open(&mod->common, HWVULKAN_DEVICE_0, (hw_device_t **)&hwdev) != 0) return 3;
    PFN_vkGetInstanceProcAddr gipa = hwdev->GetInstanceProcAddr;
    PFN_vkCreateInstance p_ci = (PFN_vkCreateInstance)gipa(0, "vkCreateInstance");
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_4 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkInstance inst = 0; p_ci(&ici, NULL, &inst);
    #define IL(n) PFN_##n p_##n = (PFN_##n)gipa(inst, #n)
    IL(vkEnumeratePhysicalDevices); IL(vkGetPhysicalDeviceMemoryProperties); IL(vkCreateDevice); IL(vkGetDeviceProcAddr);
    uint32_t cnt = 1; VkPhysicalDevice pd = 0; p_vkEnumeratePhysicalDevices(inst, &cnt, &pd);
    VkPhysicalDeviceMemoryProperties mp = {0}; p_vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &prio };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci };
    VkDevice dev = 0; p_vkCreateDevice(pd, &dci, NULL, &dev);
    #define DL(n) PFN_##n p_##n = (PFN_##n)p_vkGetDeviceProcAddr(dev, #n)
    DL(vkGetDeviceQueue); DL(vkCreateCommandPool); DL(vkAllocateCommandBuffers); DL(vkResetCommandBuffer);
    DL(vkBeginCommandBuffer); DL(vkEndCommandBuffer); DL(vkCreateImage); DL(vkDestroyImage);
    DL(vkGetImageMemoryRequirements); DL(vkBindImageMemory); DL(vkCreateImageView); DL(vkDestroyImageView);
    DL(vkCreateSampler); DL(vkCreateBuffer); DL(vkGetBufferMemoryRequirements); DL(vkBindBufferMemory);
    DL(vkAllocateMemory); DL(vkMapMemory); DL(vkCreateShaderModule); DL(vkCreateDescriptorSetLayout);
    DL(vkCreateDescriptorPool); DL(vkAllocateDescriptorSets); DL(vkUpdateDescriptorSets);
    DL(vkCreatePipelineLayout); DL(vkCreateComputePipelines); DL(vkCreateGraphicsPipelines);
    DL(vkCreateRenderPass); DL(vkDestroyRenderPass); DL(vkCreateFramebuffer); DL(vkDestroyFramebuffer);
    DL(vkDestroyPipeline); DL(vkCmdBeginRenderPass); DL(vkCmdEndRenderPass);
    DL(vkCmdDraw); DL(vkCmdBindPipeline); DL(vkCmdBindDescriptorSets);
    DL(vkCmdDispatch); DL(vkQueueSubmit); DL(vkQueueWaitIdle);

    /* Part 1: DXVK D3D11 format-family UBWC sizes (1024^2: 4Bpp 4194304=no-UBWC / 4210688=UBWC; 8Bpp 8388608 / 8421376) */
    const VkFormat f_rgba_srgb[2] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB };
    const VkFormat f_rgba_typ[5]  = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R8G8B8A8_UINT, VK_FORMAT_R8G8B8A8_SNORM, VK_FORMAT_R8G8B8A8_SINT };
    const VkFormat f_bgra_srgb[2] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB };
    const VkFormat f_r10a2_typ[2] = { VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_A2B10G10R10_UINT_PACK32 };
    const VkFormat f_rgba16_typ[5]= { VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_UNORM, VK_FORMAT_R16G16B16A16_UINT, VK_FORMAT_R16G16B16A16_SNORM, VK_FORMAT_R16G16B16A16_SINT };
    const VkFormat f_r32_typ[3]   = { VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32_UINT, VK_FORMAT_R32_SINT };
    printf("  DXVK_UBWC(1024^2): RGBA8_sRGB=%llu RGBA8_TYP=%llu BGRA8_sRGB=%llu R10A2_TYP=%llu RGBA16_TYP=%llu R32_TYP=%llu\n",
        (unsigned long long)probe_sz(p_vkCreateImage, p_vkGetImageMemoryRequirements, p_vkDestroyImage, dev, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, f_rgba_srgb, 2),
        (unsigned long long)probe_sz(p_vkCreateImage, p_vkGetImageMemoryRequirements, p_vkDestroyImage, dev, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, f_rgba_typ, 5),
        (unsigned long long)probe_sz(p_vkCreateImage, p_vkGetImageMemoryRequirements, p_vkDestroyImage, dev, VK_FORMAT_B8G8R8A8_UNORM, VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, f_bgra_srgb, 2),
        (unsigned long long)probe_sz(p_vkCreateImage, p_vkGetImageMemoryRequirements, p_vkDestroyImage, dev, VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, f_r10a2_typ, 2),
        (unsigned long long)probe_sz(p_vkCreateImage, p_vkGetImageMemoryRequirements, p_vkDestroyImage, dev, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, f_rgba16_typ, 5),
        (unsigned long long)probe_sz(p_vkCreateImage, p_vkGetImageMemoryRequirements, p_vkDestroyImage, dev, VK_FORMAT_R32_SFLOAT, VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, f_r32_typ, 3));

    /* Part 2: Render-pass (half UBWC fast-clear + half gradient) into MUTABLE RGBA8 (no list) */
    VkQueue q = 0; p_vkGetDeviceQueue(dev, 0, 0, &q);
    VkCommandPoolCreateInfo pool_ci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT };
    VkCommandPool pool = 0; p_vkCreateCommandPool(dev, &pool_ci, NULL, &pool);
    VkCommandBuffer cb = 0;
    VkCommandBufferAllocateInfo cb_ai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .commandBufferCount = 1 };
    p_vkAllocateCommandBuffers(dev, &cb_ai, &cb);

    VkImage mutImg = 0; VkDeviceMemory mutMem = 0;
    VkImageCreateInfo mi_ci = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT,
        .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {256, 256, 1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT };
    p_vkCreateImage(dev, &mi_ci, NULL, &mutImg);
    VkMemoryRequirements mr = {0}; p_vkGetImageMemoryRequirements(dev, mutImg, &mr);
    VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size,
        .memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
    p_vkAllocateMemory(dev, &mai, NULL, &mutMem); p_vkBindImageMemory(dev, mutImg, mutMem, 0);

    VkBuffer outBuf = 0; VkDeviceMemory outMem = 0;
    VkBufferCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 256*256*4, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT };
    p_vkCreateBuffer(dev, &bci, NULL, &outBuf);
    p_vkGetBufferMemoryRequirements(dev, outBuf, &mr);
    mai.allocationSize = mr.size; mai.memoryTypeIndex = find_mem(&mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    p_vkAllocateMemory(dev, &mai, NULL, &outMem); p_vkBindBufferMemory(dev, outBuf, outMem, 0);
    uint32_t *outPx = NULL; p_vkMapMemory(dev, outMem, 0, mr.size, 0, (void**)&outPx);

    VkSamplerCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    VkSampler samp = 0; p_vkCreateSampler(dev, &sci, NULL, &samp);
    VkDescriptorSetLayoutBinding dbs[2] = {
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL }
    };
    VkDescriptorSetLayoutCreateInfo dsl_ci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = dbs };
    VkDescriptorSetLayout dsl = 0; p_vkCreateDescriptorSetLayout(dev, &dsl_ci, NULL, &dsl);
    VkPipelineLayoutCreateInfo pl_ci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl };
    VkPipelineLayout pl = 0; p_vkCreatePipelineLayout(dev, &pl_ci, NULL, &pl);
    VkShaderModule sm[3] = {
        load_spv(p_vkCreateShaderModule, dev, "reports/spv/mut_f4.comp.spv"),
        load_spv(p_vkCreateShaderModule, dev, "reports/spv/mut_u32.comp.spv"),
        load_spv(p_vkCreateShaderModule, dev, "reports/spv/mut_u16x2.comp.spv")
    };
    VkComputePipelineCreateInfo cmp_ci[3] = {
        { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm[0], .pName = "main" }, .layout = pl },
        { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm[1], .pName = "main" }, .layout = pl },
        { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm[2], .pName = "main" }, .layout = pl }
    };
    VkPipeline cp[3] = {0}; p_vkCreateComputePipelines(dev, 0, 3, cmp_ci, NULL, cp);
    VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 } };
    VkDescriptorPoolCreateInfo dp_ci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 2, .poolSizeCount = 2, .pPoolSizes = ps };
    VkDescriptorPool dp = 0; p_vkCreateDescriptorPool(dev, &dp_ci, NULL, &dp);
    VkDescriptorSetAllocateInfo ds_ai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &dsl };
    VkDescriptorSet ds = 0; p_vkAllocateDescriptorSets(dev, &ds_ai, &ds);

    VkShaderModule sm_v = load_spv(p_vkCreateShaderModule, dev, "reports/spv/fs_grad.vert.spv");
    VkShaderModule sm_f = load_spv(p_vkCreateShaderModule, dev, "reports/spv/fs_grad.frag.spv");
    VkPipelineShaderStageCreateInfo stgs[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = sm_v, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = sm_f, .pName = "main" }
    };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkViewport vp = { 0, 0, 256, 256, 0, 1 };
    VkRect2D sc = { {0,0}, {128,256} }; /* Left half drawn, right half stays UBWC fast-clear */
    VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &vp, .scissorCount = 1, .pScissors = &sc };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba = { .colorWriteMask = 0xF };
    VkPipelineColorBlendStateCreateInfo cbs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba };
    VkPipelineLayoutCreateInfo gpl_ci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    VkPipelineLayout gpl = 0; p_vkCreatePipelineLayout(dev, &gpl_ci, NULL, &gpl);

    VkFormat rt_fmts[2] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM };
    const char *rt_names[2] = { "RT_RGBA8", "RT_BGRA8" };
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };

    for (int r = 0; r < 2; r++) {
        VkImageViewCreateInfo rt_ivci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = mutImg,
            .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = rt_fmts[r], .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
        VkImageView rt_iv = 0; p_vkCreateImageView(dev, &rt_ivci, NULL, &rt_iv);
        VkAttachmentDescription att = { .format = rt_fmts[r], .samples = VK_SAMPLE_COUNT_1_BIT,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkAttachmentReference aref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkSubpassDescription subp = { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &aref };
        VkRenderPassCreateInfo rp_ci = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &att, .subpassCount = 1, .pSubpasses = &subp };
        VkRenderPass rp = 0; p_vkCreateRenderPass(dev, &rp_ci, NULL, &rp);
        VkFramebufferCreateInfo fb_ci = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp, .attachmentCount = 1, .pAttachments = &rt_iv, .width = 256, .height = 256, .layers = 1 };
        VkFramebuffer fb = 0; p_vkCreateFramebuffer(dev, &fb_ci, NULL, &fb);
        VkGraphicsPipelineCreateInfo gp_ci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stgs,
            .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs,
            .pMultisampleState = &ms, .pColorBlendState = &cbs, .layout = gpl, .renderPass = rp };
        VkPipeline gp = 0; p_vkCreateGraphicsPipelines(dev, 0, 1, &gp_ci, NULL, &gp);

        VkClearValue cv = { .color = {{ 51.0f/255.0f, 102.0f/255.0f, 153.0f/255.0f, 204.0f/255.0f }} };
        VkRenderPassBeginInfo rpbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = fb, .renderArea = {{0,0},{256,256}}, .clearValueCount = 1, .pClearValues = &cv };
        p_vkResetCommandBuffer(cb, 0); p_vkBeginCommandBuffer(cb, &bi);
        p_vkCmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
        p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
        p_vkCmdDraw(cb, 3, 1, 0, 0);
        p_vkCmdEndRenderPass(cb);
        p_vkEndCommandBuffer(cb);
        p_vkQueueSubmit(q, 1, &si, 0); p_vkQueueWaitIdle(q);

        VkFormat fmts[5] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R32_UINT, VK_FORMAT_R16G16_UINT };
        int pidx[5] = { 0, 0, 0, 1, 2 };
        const char *fnames[5] = { "RGBA8", "BGRA8", "SRGB", "R32U", "R16G16U" };
        printf("  %s_alias:", rt_names[r]);
        int ntest = (r == 0) ? 5 : 2;
        for (int f = 0; f < ntest; f++) {
            VkImageViewCreateInfo iv_ci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = mutImg,
                .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmts[f], .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
            VkImageView iv = 0; p_vkCreateImageView(dev, &iv_ci, NULL, &iv);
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
            if (f == 2) {
                printf(" %s=hash:%08x", fnames[f], fnv1a(outPx, 256*256));
            } else {
                int bad_draw = 0, bad_clr = 0; uint32_t fg = 0, fe = 0;
                int swap_rb = (r == 0 && f == 1) || (r == 1 && f == 0);
                for (uint32_t y = 0; y < 256; y++) for (uint32_t x = 0; x < 256; x++) {
                    uint32_t cr = (x < 128) ? x : 51u;
                    uint32_t cg = (x < 128) ? y : 102u;
                    uint32_t cbv = (x < 128) ? ((x + y) & 0xffu) : 153u;
                    uint32_t exp = swap_rb ? (cbv | (cg << 8) | (cr << 16) | (204u << 24))
                                           : (cr | (cg << 8) | (cbv << 16) | (204u << 24));
                    if (outPx[y*256+x] != exp) {
                        if (!bad_draw && !bad_clr) { fg = outPx[y*256+x]; fe = exp; }
                        if (x < 128) bad_draw++; else bad_clr++;
                    }
                }
                printf(" %s=%d/%d", fnames[f], bad_draw, bad_clr);
                if (bad_draw || bad_clr) printf("(0x%08x!=0x%08x)", fg, fe);
            }
            p_vkDestroyImageView(dev, iv, NULL);
        }
        printf("\n");
        p_vkDestroyPipeline(dev, gp, NULL); p_vkDestroyFramebuffer(dev, fb, NULL);
        p_vkDestroyRenderPass(dev, rp, NULL); p_vkDestroyImageView(dev, rt_iv, NULL);
    }
    return 0;
}
