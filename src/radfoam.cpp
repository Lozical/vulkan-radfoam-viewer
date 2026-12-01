#ifdef ANDROID_VERTEX_CHUNKS
#include "vertex_chunks.hpp"
#endif
#include "radfoam.hpp"
#include <stdexcept>
#include <fstream>
#include <queue>
#include <functional>

#pragma pack(push, 1)
struct RawVertex
{
    float x, y, z;
    float density;
    uint32_t adjacency_offset;
    float sh_coeffs[48];
};

#pragma pack(pop)

void RadFoam::parseHeader(std::istream &is)
{
    auto readLine = [&is] {
        std::string line;
        if (!std::getline(is, line))
            throw std::runtime_error("Unexpected end of PLY header");
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        return line;
    };

    if (readLine() != "ply")
        throw std::runtime_error("Invalid PLY file");
    if (readLine().find("binary_little_endian") == std::string::npos)
        throw std::runtime_error("Only binary little-endian PLY is supported");
    if (sscanf(readLine().c_str(), "element vertex %u", &numVertices) != 1 || numVertices == 0)
        throw std::runtime_error("Missing or empty PLY vertex element");

    for (int i = 0; i < 53; ++i)
        readLine();

    if (sscanf(readLine().c_str(), "element adjacency %u", &numAdjacency) != 1 || numAdjacency == 0)
        throw std::runtime_error("Missing or empty PLY adjacency element");
    if (readLine() != "property uint adjacency")
        throw std::runtime_error("Invalid PLY adjacency property");
    if (readLine() != "end_header")
        throw std::runtime_error("PLY header not properly terminated");
}

void RadFoam::parseVertexData(std::istream &is)
{
    vertices.resize(numVertices);

    std::vector<RawVertex> rawVertices(numVertices);
    is.read(reinterpret_cast<char *>(rawVertices.data()),
            numVertices * sizeof(RawVertex));

    if (!is) throw std::runtime_error("PLY vertex data incomplete");

    for (size_t i = 0; i < numVertices; ++i)
    {
        auto &src = rawVertices[i];
        auto &dst = vertices[i];
        dst.pos = glm::vec4(src.x, src.y, src.z, 0);
        dst.offset = src.adjacency_offset;
        dst.density = src.density;
        std::copy_n(src.sh_coeffs, 48, dst.sh_coeffs.begin());
    }
}

void RadFoam::parseAdjacencyData(std::istream &is)
{
    adjacency.resize(numAdjacency);
    is.read(reinterpret_cast<char *>(adjacency.data()),
            numAdjacency * sizeof(uint32_t));

    if (!is) throw std::runtime_error("PLY adjacency data incomplete");
}

RadFoam::RadFoam(std::shared_ptr<RadFoamVulkanArgs> pArgs)
{
    auto startTime = std::chrono::high_resolution_clock::now();

    std::ifstream ifs(pArgs->scenePath, std::ios::binary);
    if (!ifs) throw std::runtime_error("Could not open scene " + pArgs->scenePath);

    parseHeader(ifs);
    parseVertexData(ifs);
    parseAdjacencyData(ifs);
    uploadRadFoam();

    auto endTime = std::chrono::high_resolution_clock::now();
    std::cout << "Loading RadFoam Scene: "
              << std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count()
              << "ms" << std::endl;
}

void RadFoam::uploadRadFoam()
{
    auto &context = VulkanContext::getContext();
    const size_t vertexBufferSize = sizeof(RadFoamVertex) * vertices.size();
    const size_t adjacencyBufferSize = sizeof(uint32_t) * adjacency.size();

    vertexBuffer = std::make_shared<Buffer>(vertexBufferSize,
                                            VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                            VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE);

    vertexBuffer->uploadData(vertices.data(), vertexBufferSize);

    // Keep traversal data densely packed for indexed neighbor reads.
    struct GeometryVertex
    {
        float x, y, z;
        uint32_t adjacencyEnd;
    };
    static_assert(sizeof(GeometryVertex) == 16);
    std::vector<GeometryVertex> geometry;
    geometry.reserve(vertices.size());
    for (const auto& vertex : vertices)
        geometry.push_back({vertex.pos.x, vertex.pos.y, vertex.pos.z, vertex.offset});

    const VkDeviceSize geometryBytes = geometry.size() * sizeof(GeometryVertex);
    geometryBuffer = std::make_shared<Buffer>(geometryBytes,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE);
    geometryBuffer->uploadData(geometry.data(), geometryBytes);

    adjacencyBuffer = std::make_shared<Buffer>(adjacencyBufferSize,
                                               VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                                   VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                               VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE);
    adjacencyBuffer->uploadData(adjacency.data(), adjacencyBufferSize);
}

AABBTree::AABBTree(std::shared_ptr<RadFoam> pModel) : pModel(pModel)
{
    auto getLevel = [](uint32_t x)
    { return x > 1 ? glm::log2(x - 1) + 1 : 1; };

    auto numVertices = pModel->getNumVertices();
    numLevels = getLevel(numVertices);

    size_t aabbBufferSize = sizeof(AABB) * (1 << numLevels);
    aabbBuffer = std::make_shared<Buffer>(aabbBufferSize,
                                          VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                              VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                          VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE);

    buildAABBLeaves();
    buildAABBTree();
    downloadAABBTree();
    std::cout << "Initialize AABB Tree: numLevels(" << numLevels << ")" << std::endl;
}

void AABBTree::buildAABBLeaves()
{
    auto &context = VulkanContext::getContext();
    auto shader = std::make_shared<Shader>("src/shader/spv/build_leaves.comp.spv");

    // Create descriptor set
    std::vector<DescriptorSet::BindingInfo> bindings = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}, // Vertex Buffer
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}  // AABB Buffer
    };
#ifdef ANDROID_VERTEX_CHUNKS
    bindings.erase(bindings.begin());
    for (uint32_t binding = 2; binding < 6; ++binding)
        bindings.push_back({binding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT});
#endif
    auto set = std::make_shared<DescriptorSet>(bindings);
#ifdef ANDROID_VERTEX_CHUNKS
    bindVertexChunks(*set, *pModel, 2);
#else
    set->bindBuffers(0, {pModel->getVertexBuffer()->getBuffer()});
#endif
    set->bindBuffers(1, {aabbBuffer->getBuffer()});

    // Create compute pipeline
    std::vector<VkDescriptorSetLayout> descriptorSetLayouts{set->getDescriptorSetLayout()};
    std::vector<VkPushConstantRange> pushConstants;
#ifdef ANDROID_VERTEX_CHUNKS
    pushConstants.push_back({VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t)});
#endif
    auto pipeline = std::make_shared<ComputePipeline>(
        shader->shaderModule, descriptorSetLayouts, pushConstants);
    pipeline->addDescriptorSet(set);

    auto cmd = context.beginSingleTimeCommands();
    pipeline->bindDescriptorSets(cmd);
#ifdef ANDROID_VERTEX_CHUNKS
    uint32_t vertexCount = pModel->getNumVertices();
    pipeline->pushConstants(cmd, VK_SHADER_STAGE_COMPUTE_BIT, sizeof(vertexCount), &vertexCount);
#endif
    auto workGroups = ((1 << numLevels - 1) + 255) / 256;
    vkCmdDispatch(cmd, workGroups, 1, 1);
    context.endSingleTimeCommands(cmd);

    std::vector<AABB> tmp(1u << numLevels);
    aabbBuffer->downloadData(tmp.data(), aabbBuffer->getSize());

    // int x = 10000;
    // std::cout << x << std::endl;
    // for (int i = x; i < x + 1; i++)
    // {
    //     // std::cout << tmp[i].min[0] << ' ';
    //     // std::cout << tmp[i].min[1] << ' ';
    //     // std::cout << tmp[i].min[2] << std::endl;
    //     // std::cout << tmp[i].max[0] << ' ';
    //     // std::cout << tmp[i].max[1] << ' ';
    //     // std::cout << tmp[i].max[2] << std::endl;
    //     std::cout << pModel->vertices[i * 2].sh_coeffs[0] << ' ';
    //     std::cout << pModel->vertices[i * 2].sh_coeffs[47] << ' ';
    //     // std::cout << pModel->vertices[i * 2].pos_offset[1] << ' ';
    //     // std::cout << pModel->vertices[i * 2].pos_offset[2] << std::endl;
    //     // std::cout << pModel->vertices[i * 2 + 1].pos_offset[0] << ' ';
    //     // std::cout << pModel->vertices[i * 2 + 1].pos_offset[1] << ' ';
    //     // std::cout << pModel->vertices[i * 2 + 1].pos_offset[2] << std::endl;
    //     std::cout << std::endl;
    // }
    // for (int i = 0; i < 100; i++) std::cout << pModel->vertices[i].offset << ' ';
    // std::cout << std::endl;
    
    // for (int i = 0; i < 100; i++) std::cout << pModel->adjacency[i] << ' ';
    // std::cout << std::endl;
}

void AABBTree::buildAABBTree()
{
    if (numLevels == 1)
        return;

    auto &context = VulkanContext::getContext();
    auto shader = std::make_shared<Shader>("src/shader/spv/build_tree.comp.spv");

    // Create descriptor set
    std::vector<DescriptorSet::BindingInfo> bindings = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}, // AABB Buffer
    };
    auto set = std::make_shared<DescriptorSet>(bindings);
    set->bindBuffers(0, {aabbBuffer->getBuffer()});

    // Create compute pipeline
    std::vector<VkDescriptorSetLayout> descriptorSetLayouts{set->getDescriptorSetLayout()};
    std::vector<VkPushConstantRange> pushConstants{
        {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Constants)}};
    auto pipeline = std::make_shared<ComputePipeline>(
        shader->shaderModule, descriptorSetLayouts, pushConstants);
    pipeline->addDescriptorSet(set);

    auto cmd = context.beginSingleTimeCommands();
    pipeline->bindDescriptorSets(cmd);
    for (int i = numLevels - 2; i >= 0; i--)
    {
        Constants cons{(1u << i),                          // Total nodes in this level
                       (1u << numLevels) - (1u << i + 1)}; // First node's offset in AABB Buffer

        pipeline->pushConstants(cmd, VK_SHADER_STAGE_COMPUTE_BIT, sizeof(Constants), &cons);

        auto workGroups = (cons.numNodes + 255) / 256;
        vkCmdDispatch(cmd, workGroups, 1, 1);

        VkMemoryBarrier barrier = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             0, 1, &barrier, 0, nullptr, 0, nullptr);
    }
    context.endSingleTimeCommands(cmd);

    // std::vector<AABB> tmp(1u << numLevels);
    // aabbBuffer->downloadData(tmp.data(), aabbBuffer->getSize());

    // int x = 2097152;
    // // int x = 1048576 + 3;
    // std::cout << x << std::endl;
    // for (int i = x - 5; i < x; i++)
    // {
    //     std::cout << tmp[i].min[0] << ' ';
    //     std::cout << tmp[i].min[1] << ' ';
    //     std::cout << tmp[i].min[2] << std::endl;
    //     std::cout << tmp[i].max[0] << ' ';
    //     std::cout << tmp[i].max[1] << ' ';
    //     std::cout << tmp[i].max[2] << std::endl;
    //     // std::cout << pModel->vertices[i * 2].pos_offset[0] << ' ';
    //     // std::cout << pModel->vertices[i * 2].pos_offset[1] << ' ';
    //     // std::cout << pModel->vertices[i * 2].pos_offset[2] << std::endl;
    //     // std::cout << pModel->vertices[i * 2 + 1].pos_offset[0] << ' ';
    //     // std::cout << pModel->vertices[i * 2 + 1].pos_offset[1] << ' ';
    //     // std::cout << pModel->vertices[i * 2 + 1].pos_offset[2] << std::endl;
    //     std::cout << std::endl;
    // }
}

void AABBTree::downloadAABBTree()
{
    aabbTree.resize(1 << numLevels);
    aabbBuffer->downloadData(aabbTree.data(), aabbBuffer->getSize());
}

uint32_t AABBTree::nearestNeighbor(glm::vec3 &pos)
{
//     auto printVec3 = [](auto &a)
//     {
//         std::cout << a[0] << ' ' << a[1] << ' ' << a[2] << std::endl;
//     };
    // auto distance2Node = [&printVec3](AABBTree::AABB &node, glm::vec3 &p) -> float
    auto distance2Node = [](AABBTree::AABB &node, glm::vec3 &p) -> float
    {
        glm::vec3 d = glm::max(glm::max(node.min - p, glm::vec3(0)), p - node.max);
        auto outDist = glm::length(d);
        auto inDist = std::min(node.max.x - p.x, p.x - node.min.x);
        inDist = std::min(inDist, std::min(node.max.y - p.y, p.y - node.min.y));
        inDist = std::min(inDist, std::min(node.max.z - p.z, p.z - node.min.z));

        return outDist > 1e-6 ? outDist : -inDist;
    };

    uint32_t minIdx = -1;
    float minDist = std::numeric_limits<float>::max();;

    std::function<uint32_t(uint32_t, uint32_t)> check =
        [&](uint32_t idx, uint32_t level)
    {

        auto level_start = ((1 << numLevels) - (1 << level + 1));
        auto node_idx = (level_start + idx);
        // std::cout << "DFS: " << node_idx << ' ' << level << std::endl;

        if (level == numLevels - 1)
        {
            uint32_t point_start_idx = node_idx * 2;

            for (uint32_t i = 0; i < 2; ++i)
            {
                uint32_t pointIdx = point_start_idx + i;
                pointIdx = std::min(pointIdx, pModel->getNumVertices() - 1);

                auto point = glm::vec3(pModel->getVertices()[pointIdx].pos);

                float dist = glm::length(pos - point);

                if (dist < minDist)
                    minDist = dist, minIdx = pointIdx;
            }
            return 0;
        }
        float dist = distance2Node(aabbTree[node_idx], pos);
        if (dist < minDist) return 0;
        else return 1;
    };

    uint32_t current_depth = 0;
    uint32_t current_node = 0;

    for (;;) {
        auto action = check(current_node, current_depth);
        // std::cout << "action: " << action << std::endl;
        if (action == 0 &&
                   current_depth != numLevels - 1) {
            current_node = 2 * current_node;
            current_depth++;
            continue;
        }

        current_node++;

        uint32_t step_up_amount =
            std::min(__builtin_ctz(current_node), (int)current_depth);

        current_depth -= step_up_amount;
        current_node = current_node >> step_up_amount;

        uint32_t div = numLevels - current_depth;
        uint32_t current_width = (pModel->getNumVertices() + (1 << div) - 1) >> div;

        if (current_node >= current_width)
            break;
    }
    return minIdx;
}