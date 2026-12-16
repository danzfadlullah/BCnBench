#version 450

layout(set = 0, binding = 0) uniform SceneUbo {
    mat4 viewProj;
    vec4 camPosFog;
    vec4 sunDir;
    vec4 sunCol;
    vec4 keyLightPos;
    vec4 keyLightCol;
    vec4 rimLightPos;
    vec4 rimLightCol;
    vec4 fogColor;
    vec4 cullPlane;
} uScene;

struct BatchInfo {
    mat4 model;
    vec4 bounds;
    vec4 tint;
    vec4 param;
    uvec4 drawMeta;
};

layout(std140, set = 0, binding = 1) buffer BatchTable {
    BatchInfo batches[64];
} uBatches;

layout(push_constant) uniform PushData {
    uint batchIndex;
    uint pad0;
    uint pad1;
    uint pad2;
} uPush;

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNorm;
layout(location = 2) in vec3 inTan;
layout(location = 3) in vec2 inUv;
layout(location = 4) in vec4 inCol;

layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outWorldNorm;
layout(location = 2) out vec3 outWorldTan;
layout(location = 3) out vec2 outUv;
layout(location = 4) out vec4 outVertCol;
layout(location = 5) out vec4 outTint;
layout(location = 6) out vec4 outParam;

void main() {
    BatchInfo b = uBatches.batches[uPush.batchIndex];
    vec4 wp = b.model * vec4(inPos, 1.0);
    gl_Position = uScene.viewProj * wp;
    outWorldPos = wp.xyz;
    outWorldNorm = normalize((b.model * vec4(inNorm, 0.0)).xyz);
    outWorldTan = normalize((b.model * vec4(inTan, 0.0)).xyz);
    outUv = inUv;
    outVertCol = inCol;
    outTint = b.tint;
    outParam = b.param;
}
