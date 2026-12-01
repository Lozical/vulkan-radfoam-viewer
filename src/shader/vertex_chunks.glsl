const uint VERTEX_CHUNK_SIZE = 524288u;

layout(std430, set = 0, binding = VERTEX_BINDING) readonly buffer Chunk0 { Vertex vertices0[]; };
layout(std430, set = 0, binding = VERTEX_BINDING + 1) readonly buffer Chunk1 { Vertex vertices1[]; };
layout(std430, set = 0, binding = VERTEX_BINDING + 2) readonly buffer Chunk2 { Vertex vertices2[]; };
layout(std430, set = 0, binding = VERTEX_BINDING + 3) readonly buffer Chunk3 { Vertex vertices3[]; };

#define VERTEX_FIELD(index, field) ( \
    (uint(index) / VERTEX_CHUNK_SIZE == 0u) ? vertices0[uint(index) % VERTEX_CHUNK_SIZE].field : \
    (uint(index) / VERTEX_CHUNK_SIZE == 1u) ? vertices1[uint(index) % VERTEX_CHUNK_SIZE].field : \
    (uint(index) / VERTEX_CHUNK_SIZE == 2u) ? vertices2[uint(index) % VERTEX_CHUNK_SIZE].field : \
                                             vertices3[uint(index) % VERTEX_CHUNK_SIZE].field )
