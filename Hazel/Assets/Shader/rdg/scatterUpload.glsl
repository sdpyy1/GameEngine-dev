#version 450

#ifdef COMPUTE_SHADER
layout(local_size_x = 64) in;
layout(std430, set = 0, binding = 0) readonly buffer ScatterBuffer { uint indices[]; };
layout(std430, set = 0, binding = 1) readonly buffer UploadBuffer { uint data[]; };
layout(std430, set = 0, binding = 2) writeonly buffer DestinationBuffer { uint dst[]; };
layout(push_constant) uniform ScatterParameters
{
    uint wordCount;
    uint wordsPerElement;
};

void main()
{
    uint word = gl_GlobalInvocationID.x + gl_WorkGroupID.y * gl_NumWorkGroups.x * gl_WorkGroupSize.x;
    if (word >= wordCount)
        return;

    uint element = word / wordsPerElement;
    uint offset = word % wordsPerElement;
    dst[indices[element] * wordsPerElement + offset] = data[word];
}
#endif
