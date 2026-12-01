#include "bonsai_renderer.hpp"

#include "bonsai_camera.hpp"
#include "vertex_chunks.hpp"

#include <android/log.h>
#include <algorithm>
#include <cmath>

struct BonsaiRenderer::RenderTarget {
    VkDevice device;
    uint32_t width;
    uint32_t height;
    Buffer output;
    Image image;
    VkImageView view = VK_NULL_HANDLE;
    std::vector<uint32_t> pixels;
    bool initialized = false;

    RenderTarget(VkDevice device, uint32_t width, uint32_t height)
        : device(device), width(width), height(height),
          output(VkDeviceSize(width) * height * sizeof(uint32_t), VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                 VMA_MEMORY_USAGE_AUTO_PREFER_HOST, 0, true),
          image(VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, {width, height, 1},
                VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE),
          pixels(size_t(width) * height)
    {
        VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        info.image = image.getImage();
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = image.getFormat();
        info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        ERR_GUARD_VULKAN(vkCreateImageView(device, &info, nullptr, &view));
    }

    ~RenderTarget() { vkDestroyImageView(device, view, nullptr); }
};

BonsaiRenderer::BonsaiRenderer(const std::string& shaderPath, RadFoam& model, AABBTree& tree)
    : ctx(VulkanContext::getContext()), tree(tree),
      uniform(sizeof(Renderer::UniformData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
              VMA_MEMORY_USAGE_AUTO_PREFER_HOST, 0, true)
{
    Shader shader(shaderPath);
    std::vector<DescriptorSet::BindingInfo> inputBindings{
        {0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT},
        {2,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT}};
    for (uint32_t binding = 3; binding < 7; ++binding)
        inputBindings.push_back({binding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT});
    inputBindings.push_back({7, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT});
    auto input = std::make_shared<DescriptorSet>(inputBindings);
    target = std::make_shared<DescriptorSet>(std::vector<DescriptorSet::BindingInfo>{
        {0,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT}});
    input->bindBuffers(0,{uniform.getBuffer()});
    bindVertexChunks(*input, model, 3);
    input->bindBuffers(7, {model.getGeometryBuffer()->getBuffer()});
    input->bindBuffers(2,{model.getAdjacencyBuffer()->getBuffer()});
    pipeline = std::make_unique<ComputePipeline>(shader.shaderModule,
        std::vector<VkDescriptorSetLayout>{input->getDescriptorSetLayout(), target->getDescriptorSetLayout()});
    pipeline->addDescriptorSet(input);
    pipeline->addDescriptorSet(target);
}

BonsaiRenderer::~BonsaiRenderer() = default;

bool BonsaiRenderer::render(ANativeWindow* window, float yaw, float pitch, float radius)
{
    const int windowWidth = ANativeWindow_getWidth(window);
    const int windowHeight = ANativeWindow_getHeight(window);
    if (windowWidth <= 0 || windowHeight <= 0) return false;
    constexpr int maxShortEdge = 320;
    const double renderScale = std::min(1.0,
        double(maxShortEdge) / std::min(windowWidth, windowHeight));
    const uint32_t w = std::max(1L, std::lround(windowWidth * renderScale));
    const uint32_t h = std::max(1L, std::lround(windowHeight * renderScale));
    if (!frame || frame->width != w || frame->height != h) {
        frame = std::make_unique<RenderTarget>(ctx.getDevice(), w, h);
        target->bindImages(0, {frame->view}, VK_IMAGE_LAYOUT_GENERAL);
        __android_log_print(ANDROID_LOG_INFO, "RadFoam", "Rendering %ux%u into %dx%d window",
                            w, h, windowWidth, windowHeight);
    }
    Renderer::UniformData data{};
    bonsai::orbitCamera(yaw, pitch, radius, data.T, data.R);
    data.width = w;
    data.height = h;
    data.focal_x = data.focal_y = bonsai::referenceFocalLength * h / (bonsai::referenceWidth * 2.0f / 3.0f);
    data.startPoint = tree.nearestNeighbor(data.T);
    data.maxSteps = 1024;
    data.transmittanceThreshold = 0.001f;
    uniform.uploadData(&data, sizeof(data));
    auto cmd = ctx.beginSingleTimeCommands();
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = frame->initialized ? VK_ACCESS_TRANSFER_READ_BIT : 0;
    barrier.oldLayout = frame->initialized ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.dstAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
    barrier.newLayout=VK_IMAGE_LAYOUT_GENERAL;
    barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    barrier.image=frame->image.getImage();
    barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    vkCmdPipelineBarrier(cmd,frame->initialized ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
    pipeline->bindDescriptorSets(cmd,{0,1});
    vkCmdDispatch(cmd,(w*h+255)/256,1,1);
    barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout=VK_IMAGE_LAYOUT_GENERAL;
    barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
    VkBufferImageCopy copy{};
    copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    copy.imageExtent={uint32_t(w),uint32_t(h),1};
    vkCmdCopyImageToBuffer(cmd,frame->image.getImage(),barrier.newLayout,frame->output.getBuffer(),1,&copy);
    VkMemoryBarrier readback{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    readback.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    readback.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&readback,0,nullptr,0,nullptr);
    ctx.endSingleTimeCommands(cmd);
    frame->initialized = true;

    frame->output.downloadData(frame->pixels.data(), frame->pixels.size() * sizeof(uint32_t));
    ANativeWindow_Buffer screen{};
    if (ANativeWindow_lock(window, &screen, nullptr) != 0) return false;

    auto* destination = static_cast<uint32_t*>(screen.bits);
    // Scale the low-resolution image to the full window.
    for (int y = 0; y < screen.height; ++y) {
        const auto* row = frame->pixels.data() + size_t(y) * h / screen.height * w;
        auto* screenRow = destination + size_t(y) * screen.stride;
        for (int x = 0; x < screen.width; ++x)
            screenRow[x] = row[size_t(x) * w / screen.width];
    }
    return ANativeWindow_unlockAndPost(window) == 0;
}
