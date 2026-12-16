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

layout(set = 0, binding = 3) uniform sampler2D uTexBc1Wall;
layout(set = 0, binding = 4) uniform sampler2D uTexBc3Grate;
layout(set = 0, binding = 5) uniform sampler2D uTexBc5Norm;
layout(set = 0, binding = 6) uniform sampler2D uTexBc6Hdr;
layout(set = 0, binding = 7) uniform sampler2D uTexBc7Hero;

layout(location = 0) in vec3 inWorldPos;
layout(location = 1) in vec3 inWorldNorm;
layout(location = 2) in vec3 inWorldTan;
layout(location = 3) in vec2 inUv;
layout(location = 4) in vec4 inVertCol;
layout(location = 5) in vec4 inTint;
layout(location = 6) in vec4 inParam;

layout(location = 0) out vec4 outColor;

vec3 AcesTonemap(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    float slot = inParam.w;
    vec4 sWall = texture(uTexBc1Wall, inUv);
    vec4 sGrate = texture(uTexBc3Grate, inUv);
    vec4 sNorm = texture(uTexBc5Norm, inUv);
    vec4 sHdr = texture(uTexBc6Hdr, inUv);
    vec4 sHero = texture(uTexBc7Hero, inUv);

    vec3 albedo = sWall.rgb;
    float alpha = 1.0;
    vec3 emissive = vec3(0.0);

    if (slot > 0.5 && slot < 1.5) {
        albedo = mix(vec3(1.15, 0.28, 0.05), sGrate.rgb, sGrate.a);
        emissive = vec3(0.85, 0.18, 0.02) * (1.0 - sGrate.a);
    } else if (slot >= 1.5 && slot < 2.5) {
        albedo = mix(sWall.rgb, vec3(0.36, 0.38, 0.42), 0.55);
    } else if (slot >= 2.5 && slot < 3.5) {
        albedo = vec3(0.18, 0.08, 0.06);
        emissive = sHdr.rgb * max(0.35, inParam.z);
    } else if (slot >= 3.5) {
        albedo = sHero.rgb;
        emissive = sHero.rgb * inParam.z * 0.25;
    }

    albedo *= inTint.rgb;

    vec2 nxy = sNorm.rg * 2.0 - 1.0;
    float nz = sqrt(clamp(1.0 - dot(nxy, nxy), 0.0, 1.0));
    vec3 wn = normalize(inWorldNorm);
    vec3 wt = normalize(inWorldTan);
    vec3 wb = cross(wn, wt);
    vec3 N = normalize(mix(wn, normalize(wt * nxy.x + wb * nxy.y + wn * nz), (slot >= 1.5 && slot < 2.5) ? 1.0 : 0.35));

    vec3 camVec = uScene.camPosFog.xyz - inWorldPos;
    vec3 V = normalize(camVec);
    vec3 L = normalize(uScene.sunDir.xyz);
    vec3 H = normalize(L + V);

    float ndotl = max(dot(N, L), 0.0);
    float rough = clamp(inParam.x, 0.12, 0.95);
    float specPow = mix(96.0, 10.0, rough);
    float spec = pow(max(dot(N, H), 0.0), specPow) * mix(0.9, 0.15, rough);

    vec3 keyD = uScene.keyLightPos.xyz - inWorldPos;
    float keyAtt = 1.0 / (1.0 + 0.14 * dot(keyD, keyD));
    vec3 Lk = normalize(keyD);
    float keyNdl = max(dot(N, Lk), 0.0);

    vec3 lit = albedo * (0.20 + 0.85 * ndotl) * uScene.sunCol.rgb
             + vec3(1.0, 0.65, 0.35) * spec
             + albedo * keyNdl * uScene.keyLightCol.rgb * keyAtt
             + emissive;

    float dist = length(camVec);
    float fogT = clamp(1.0 - exp(-pow(dist * uScene.camPosFog.w, 1.3)), 0.0, 1.0);
    lit = mix(lit, uScene.fogColor.rgb, fogT);
    vec3 ldr = AcesTonemap(lit * max(0.5, uScene.sunDir.w));
    outColor = vec4(ldr, alpha);
}
