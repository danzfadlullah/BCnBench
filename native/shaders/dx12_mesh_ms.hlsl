// Reference HLSL for BCnBench DX12 Phase 8 minimal Mesh Shader probe (ms_6_5)
// Only submitted after querying D3D12_FEATURE_D3D12_OPTIONS7::MeshShaderTier.

struct MeshVert
{
    float4 pos : SV_Position;
};

[outputtopology("triangle")]
[numthreads(1, 1, 1)]
void MSMain(out vertices MeshVert verts[3], out indices uint3 tris[1])
{
    SetMeshOutputCounts(3, 1);
    verts[0].pos = float4(-1.0f, -1.0f, 0.0f, 1.0f);
    verts[1].pos = float4( 3.0f, -1.0f, 0.0f, 1.0f);
    verts[2].pos = float4(-1.0f,  3.0f, 0.0f, 1.0f);
    tris[0] = uint3(0, 1, 2);
}
