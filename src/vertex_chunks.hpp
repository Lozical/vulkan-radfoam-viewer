#pragma once

#include "radfoam.hpp"
#include <algorithm>
// Must match VERTEX_CHUNK_SIZE in shader/vertex_chunks.glsl.
inline constexpr uint32_t vertexChunkSize = 524288;

inline void bindVertexChunks(DescriptorSet& set, const RadFoam& model, uint32_t firstBinding)
{
    const auto& buffer = model.vertexBuffer;
    const VkDeviceSize chunkBytes = VkDeviceSize(vertexChunkSize) * sizeof(RadFoam::RadFoamVertex);
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(VulkanContext::getContext().getPhysicalDevice(), &properties);
    if (buffer->getSize() > 4 * chunkBytes ||
        std::min(buffer->getSize(), chunkBytes) > properties.limits.maxStorageBufferRange ||
        chunkBytes % properties.limits.minStorageBufferOffsetAlignment != 0)
        throw std::runtime_error("Scene vertex chunks exceed device limits");

    for (uint32_t chunk = 0; chunk < 4; ++chunk)
    {
        const VkDeviceSize start = chunk * chunkBytes;
        // Unused descriptors still need valid bindings.
        const VkDeviceSize offset = start < buffer->getSize() ? start : 0;
        set.bindBuffers(firstBinding + chunk, {buffer->getBuffer()},
                        offset, std::min(chunkBytes, buffer->getSize() - offset));
    }
}
