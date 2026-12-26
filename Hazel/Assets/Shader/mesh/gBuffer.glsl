#version 450 core
#include "../common/common.glsl"
#ifdef VERTEX_SHADER
layout(location = 0) out vec4 OUT_POSITION;
layout(location = 1) out vec4 OUT_PREV_POSITION;
layout(location = 2) flat out vec4 OUT_CLUSTER_COLOR;
layout(location = 3) out vec2 OUT_TEXCOORD;
layout(location = 4) out vec3 OUT_NORMAL;
layout(location = 5) out vec4 OUT_TANGENT;
layout(location = 6) out flat uint OUT_ID;

void main() 
{
    uint objectID       = gl_InstanceIndex;
    uint indexOffset    = gl_VertexIndex;

    mat4 model          = GetModelMatrix(objectID);
    mat4 prevModel      = GetPrevModelMatrix(objectID);  // 实例存储上一帧的Model矩阵
    uint index          = GetIndex(objectID, indexOffset);
    vec4 pos            = GetPosition(objectID, index);
    vec3 worldNormal    = GetWorldNormal(GetNormal(objectID, index), model);
    vec4 worldTangent   = GetWorldTangent(GetTangent(objectID, index), model);
    MeshInstanceInfo instance = GetInstanceInfo(objectID);
    OUT_CLUSTER_COLOR = vec4(0.0);
    if (instance.clusterIdOffset != 0u) {
        uint cluster = GetIndex(objectID, instance.clusterIdOffset + indexOffset / 3u);
        // PCG hash gives consecutive cluster IDs distinct, repeatable colors.
        uint state = (cluster + instance.submeshIndex * 0x9e3779b9u) * 747796405u + 2891336453u;
        uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
        vec3 rgb = unpackUnorm4x8((word >> 22u) ^ word).rgb;
        OUT_CLUSTER_COLOR = vec4(0.06 + 0.84 * rgb, 1.0);
    }
    vec2 texCoord       = GetTexCoord(objectID, index);      

    OUT_POSITION        = model * pos;
    OUT_PREV_POSITION   = prevModel * pos;   // 计算上一帧模型的世界空间位置
    OUT_TEXCOORD        = texCoord;
    OUT_NORMAL          = worldNormal;
    OUT_TANGENT         = worldTangent;
    OUT_ID              = objectID;

    gl_Position = GetCamera().viewProj * model * pos;
}

#endif

#ifdef FRAGMENT_SHADER
#include "../common/TAA.glsl"
layout(location = 0) in vec4 IN_POSITION;
layout(location = 1) in vec4 IN_PREV_POSITION;
layout(location = 2) flat in vec4 IN_CLUSTER_COLOR;
layout(location = 3) in vec2 IN_TEXCOORD;
layout(location = 4) in vec3 IN_NORMAL;
layout(location = 5) in vec4 IN_TANGENT;
layout(location = 6) in flat uint IN_ID;
layout (location = 0) out vec4 o_Position;
layout (location = 1) out vec4 o_Normal;
layout (location = 2) out vec4 o_Material;
layout (location = 3) out vec4 o_Albedo;
layout (location = 4) out vec2 o_Velocity;
void main()
{
    if (IN_CLUSTER_COLOR.a > 0.0) {
        o_Position = IN_POSITION;
        o_Normal = vec4(normalize(IN_NORMAL), 1.0);
        o_Material = vec4(1.0, 0.0, 1.0, 1.0);
        o_Albedo = vec4(IN_CLUSTER_COLOR.rgb, -1.0); // Unlit debug pixel in the floating-point G-buffer.
        o_Velocity = CalculateVelocity(IN_POSITION, IN_PREV_POSITION);
        return;
    }
    MaterialInfo material   = GetMaterialInfo(IN_ID);
    vec4 diffuse        = GetDiffuse(material, IN_TEXCOORD);
    vec4 emission       = GetEmission(material,IN_TEXCOORD);
    diffuse += emission;
    diffuse.a           = 1.0f;

    vec3 normal         = GetNormal(material, IN_TEXCOORD, IN_NORMAL, IN_TANGENT);
    float roughness     = GetRoughness(material, IN_TEXCOORD);
    float metallic      = GetMetallic(material, IN_TEXCOORD);


    o_Position    = vec4(IN_POSITION);
    o_Normal    = vec4(normal,1);
    o_Material    = vec4(roughness,metallic,1,1);   // TODO：两个位置没用，  AO贴图?
    o_Albedo    = vec4(diffuse);

    o_Velocity = CalculateVelocity(IN_POSITION,IN_PREV_POSITION);


}
#endif
