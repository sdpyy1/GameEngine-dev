#ifndef HAZEL_NANITE_GLSL
#define HAZEL_NANITE_GLSL

// FStreamingManager::BindForRead. Set 0 is normally reserved for the scene.
#ifndef NANITE_SET
#define NANITE_SET 1
#endif
layout(std430, set = NANITE_SET, binding = 0) readonly buffer NaniteHierarchy { uint naniteHierarchy[]; };
layout(std430, set = NANITE_SET, binding = 1) readonly buffer NaniteClusterPageData { uint nanitePages[]; };

const uint NANITE_INVALID = 0xffffffffu;

struct NaniteResource
{
    uint rootIndex;
    uint nodeCount;
    uint pageCount;
    uint pageDirectory;
    uint nodes;
};

struct NaniteNode
{
    vec3 center;
    float minLODError;
    vec3 halfExtent;
    float parentLODError;
    uvec4 children;
    uint numChildren;
    uint mipLevel;
    uint groupIndex;
    uint pageIndex;
    uint pageClusterOffset;
    uint numClusters;
};

struct NanitePage
{
    uint base;
    uint clusterCount;
};

struct NaniteCluster
{
    uint clusterIndex;
    uint numVertices;
    uint numTriangles;
    uint generatingGroupIndex;
    vec3 center;
    float lodError;
    vec3 halfExtent;
    float edgeLength;
    vec3 lodCenter;
    vec3 lodHalfExtent;
    uint pageBase;
    uint header;
};

// Start with MeshInstanceInfo.naniteHierarchyOffset. The BVH root need not be node zero.
bool NaniteGetResource(uint hierarchyOffset, out NaniteResource meshData)
{
    if (hierarchyOffset == NANITE_INVALID)
        return false;
    meshData.rootIndex = naniteHierarchy[hierarchyOffset];
    meshData.nodeCount = naniteHierarchy[hierarchyOffset + 1u];
    meshData.pageCount = naniteHierarchy[hierarchyOffset + 2u];
    meshData.pageDirectory = naniteHierarchy[hierarchyOffset + 3u];
    meshData.nodes = hierarchyOffset + 4u;
    return true;
}

NaniteNode NaniteLoadNode(NaniteResource meshData, uint nodeIndex)
{
    uint h = meshData.nodes + nodeIndex * 20u;
    NaniteNode node;
    node.center = uintBitsToFloat(uvec3(naniteHierarchy[h], naniteHierarchy[h+1], naniteHierarchy[h+2]));
    node.minLODError = uintBitsToFloat(naniteHierarchy[h+3]);
    node.halfExtent = uintBitsToFloat(uvec3(naniteHierarchy[h+4], naniteHierarchy[h+5], naniteHierarchy[h+6]));
    node.parentLODError = uintBitsToFloat(naniteHierarchy[h+7]);
    node.children = uvec4(naniteHierarchy[h+8], naniteHierarchy[h+9], naniteHierarchy[h+10], naniteHierarchy[h+11]);
    node.numChildren = naniteHierarchy[h+12];
    node.mipLevel = naniteHierarchy[h+13];
    node.groupIndex = naniteHierarchy[h+14];
    node.pageIndex = naniteHierarchy[h+15];
    node.pageClusterOffset = naniteHierarchy[h+16];
    node.numClusters = naniteHierarchy[h+17];
    return node;
}

// TODO: Request missing pages here when the streaming pool replaces full residency.
bool NaniteResolvePage(NaniteResource meshData, uint pageIndex, out NanitePage page)
{
    if (pageIndex >= meshData.pageCount)
        return false;
    page.base = naniteHierarchy[meshData.pageDirectory + pageIndex];
    if (page.base == NANITE_INVALID)
        return false;
    page.clusterCount = nanitePages[page.base];
    return true;
}

uvec3 NaniteRead3(uint address)
{
    return uvec3(nanitePages[address], nanitePages[address+1], nanitePages[address+2]);
}

// For a leaf, clusterInPage = node.pageClusterOffset + i, where i < node.numClusters.
NaniteCluster NaniteLoadCluster(NanitePage page, uint clusterInPage)
{
    uint h = page.base + 1u + clusterInPage * 28u;
    NaniteCluster c;
    c.header = h;
    c.pageBase = page.base;
    c.clusterIndex = nanitePages[h];
    c.numVertices = nanitePages[h+1];
    c.numTriangles = nanitePages[h+2];
    c.generatingGroupIndex = nanitePages[h+3];
    c.center = uintBitsToFloat(NaniteRead3(h+4));
    c.lodError = uintBitsToFloat(nanitePages[h+7]);
    c.halfExtent = uintBitsToFloat(NaniteRead3(h+8));
    c.edgeLength = uintBitsToFloat(nanitePages[h+11]);
    c.lodCenter = uintBitsToFloat(NaniteRead3(h+12));
    c.lodHalfExtent = uintBitsToFloat(NaniteRead3(h+16));
    return c;
}

vec3 NaniteLoadPosition(NaniteCluster c, uint vertex)
{
    return uintBitsToFloat(NaniteRead3(c.pageBase + nanitePages[c.header+15] + vertex * 3u));
}

uvec3 NaniteLoadTriangle(NaniteCluster c, uint triangle)
{
    return NaniteRead3(c.pageBase + nanitePages[c.header+19] + triangle * 3u);
}

uint NaniteLoadExternalEdge(NaniteCluster c, uint edge)
{
    uint address = c.pageBase + nanitePages[c.header+26] + edge / 4u;
    return (nanitePages[address] >> ((edge % 4u) * 8u)) & 255u;
}

struct NaniteVertex
{
    vec3 position;
    vec3 normal;
    vec4 tangent;
    vec2 texCoord;
    vec3 color;
    ivec4 boneIndices;
    vec4 boneWeights;
};

NaniteVertex NaniteLoadVertex(NaniteCluster c, uint vertex)
{
    NaniteVertex v;
    v.position = NaniteLoadPosition(c, vertex);
    uint n = nanitePages[c.header+20];
    uint t = nanitePages[c.header+21];
    uint uv = nanitePages[c.header+22];
    uint color = nanitePages[c.header+23];
    uint bones = nanitePages[c.header+24];
    uint weights = nanitePages[c.header+25];
    uint v2 = c.pageBase + 2u * vertex;
    uint v3 = c.pageBase + 3u * vertex;
    uint v4 = c.pageBase + 4u * vertex;
    v.normal = n == NANITE_INVALID ? vec3(0) : uintBitsToFloat(NaniteRead3(v3 + n));
    v.tangent = t == NANITE_INVALID ? vec4(0) : uintBitsToFloat(uvec4(NaniteRead3(v4 + t), nanitePages[v4+t+3]));
    v.texCoord = uv == NANITE_INVALID ? vec2(0) : uintBitsToFloat(uvec2(nanitePages[v2+uv], nanitePages[v2+uv+1]));
    v.color = color == NANITE_INVALID ? vec3(1) : uintBitsToFloat(NaniteRead3(v3 + color));
    v.boneIndices = bones == NANITE_INVALID ? ivec4(-1) : ivec4(NaniteRead3(v4 + bones), nanitePages[v4+bones+3]);
    v.boneWeights = weights == NANITE_INVALID ? vec4(0) : uintBitsToFloat(uvec4(NaniteRead3(v4 + weights), nanitePages[v4+weights+3]));
    return v;
}
#endif
