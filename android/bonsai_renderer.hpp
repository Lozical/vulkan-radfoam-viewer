#pragma once

#include "renderer.hpp"
#include <android/native_window.h>

class BonsaiRenderer {
public:
    BonsaiRenderer(const std::string& shaderPath, RadFoam& model, AABBTree& tree);
    ~BonsaiRenderer();

    bool render(ANativeWindow* window, float yaw, float pitch, float radius);

private:
    struct RenderTarget;

    VulkanContext& ctx;
    AABBTree& tree;
    Buffer uniform;
    std::unique_ptr<RenderTarget> frame;
    std::shared_ptr<DescriptorSet> target;
    std::unique_ptr<ComputePipeline> pipeline;
};
