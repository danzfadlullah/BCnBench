// Reference HLSL for BCnBench DX12 Phase 1 bindless descriptor heap probe (cs_6_5)
// Compiled into precompiled DXIL container bytes in native/bcn_dx12_dxil.hpp.

cbuffer BindlessDispatchCB : register(b0, space0)
{
    uint gTexIdx;
    uint gBufIdx;
    uint gElemIdx;
    uint gOutSlot;
};

Texture2D<uint4>       gTextures[] : register(t0, space0);
StructuredBuffer<uint> gBuffers[]  : register(t0, space1);
RWStructuredBuffer<uint> gOutput   : register(u0, space0);

[numthreads(1, 1, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    uint texVal = gTextures[NonUniformResourceIndex(gTexIdx)].Load(int3(0, 0, 0)).x;
    uint bufVal = gBuffers[NonUniformResourceIndex(gBufIdx)][gElemIdx];
    gOutput[gOutSlot] = texVal ^ bufVal;
}
