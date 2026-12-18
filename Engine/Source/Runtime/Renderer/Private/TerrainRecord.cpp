#include <Renderer/TerrainRecord.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/RenderTerrainTable.h>
#include <Shared/TerrainRecordLayout.h>

namespace rocks::render {

namespace {

shader::ShaderFloat4 TerrainRecordFloat4(const Vec4& value) noexcept {
    return {value.x, value.y, value.z, value.w};
}

// UE 최소 LOD 섞기 범위다(LandscapeRender.cpp:1400 — InvLODBlendRange = 1 / max(0.01, 범위)).
constexpr float TerrainMinLodBlendRange = 0.01f;

} // namespace

void PackTerrainRecord(const TerrainRenderDesc& desc, const TerrainLodGroup& group, uint32 gpuRow,
                       shader::ShaderFloat4* out) noexcept {
    const uint32 subsectionVerts = desc.subsectionSizeQuads + 1;
    const float verts = static_cast<float>(subsectionVerts);
    // UE는 heightmap 크기를 1 이상으로 둔다(:1486–1487·2344–2348).
    const float width = static_cast<float>(math::Max(desc.heightmapSize.x, 1));
    const float height = static_cast<float>(math::Max(desc.heightmapSize.y, 1));
    out[TerrainRecordHeightmapScaleBiasFloat4] = TerrainRecordFloat4(desc.heightmapScaleBias);
    out[TerrainRecordWeightmapScaleBiasFloat4] = TerrainRecordFloat4(desc.weightmapScaleBias);
    // UE SubsectionOffsetParams(LandscapeRender.cpp:2330) — heightmap subsection offset은
    // subsection 정점 수 / heightmap 크기다.
    out[TerrainRecordSubsectionOffsetFloat4] = {verts / width, verts / height,
                                                desc.weightmapSubsectionOffset.x,
                                                static_cast<float>(desc.subsectionSizeQuads)};
    // UE SubsectionSizeVertsLayerUVPan(:2324) — layer UV 이동은 SectionBase다.
    out[TerrainRecordSubsectionSizeFloat4] = {
        verts, 1.0f / static_cast<float>(desc.subsectionSizeQuads),
        static_cast<float>(desc.sectionBase.x), static_cast<float>(desc.sectionBase.y)};
    out[TerrainRecordLodFloat4] = {static_cast<float>(desc.numSubsections),
                                   static_cast<float>(desc.lastLodIndex),
                                   static_cast<float>(desc.lodBias),
                                   1.0f / math::Max(TerrainMinLodBlendRange, desc.lodBlendRange)};
    out[TerrainRecordGroupFloat4] = {
        static_cast<float>(group.offset), static_cast<float>(group.min.x),
        static_cast<float>(group.min.y), static_cast<float>(group.size.x)};
    out[TerrainRecordGridFloat4] = {
        static_cast<float>(group.size.y), static_cast<float>(desc.gridCoord.x),
        static_cast<float>(desc.gridCoord.y), desc.weightmapSubsectionOffset.y};
    out[TerrainRecordHeightmapSizeFloat4] = {width, height, 1.0f / width, 1.0f / height};
    out[TerrainRecordInstanceFloat4] = {static_cast<float>(gpuRow & TerrainRecordGpuRowLowMask),
                                        static_cast<float>(gpuRow >> TerrainRecordGpuRowHighShift),
                                        0.0f, 0.0f};
}

} // namespace rocks::render
