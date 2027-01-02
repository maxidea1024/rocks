#include <Renderer/GpuScene.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <Platform/Fatal.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/ElementRangeList.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <Renderer/PolyteSectionTable.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>
#include <Shared/GpuSceneLayout.h>
#include <Task/ParallelFor.h>
#include <TraceCapture/TraceCpuScope.h>

#include "GpuSceneTransform.h"

namespace rocks::render {

namespace {

// 편집 선택 표시(RenderInstanceEditorSelectionMask)를 GPU Scene 표시 비트로 옮긴다(49.5·45.2.13절).
uint32 EditorGpuSceneFlags(uint32 renderFlags) noexcept {
    const uint32 outline =
        (renderFlags & RenderInstanceEditorOutlineMask) >> RenderInstanceEditorOutlineShift;
    return ((renderFlags & RenderInstanceEditorSelected) != 0 ? GpuSceneInstanceFlagEditorSelected
                                                              : 0u) |
           ((renderFlags & RenderInstanceEditorSubdued) != 0 ? GpuSceneInstanceFlagEditorSubdued
                                                             : 0u) |
           (outline << GpuSceneInstanceEditorOutlineShift);
}

// 장면 행의 표시 비트 가운데 행렬식 부호와 Polyte를 뺀 것이다.
uint32 InstanceGpuSceneFlags(const RenderScene& scene, uint32 sceneRow) noexcept {
    const uint32 renderFlags = scene.Flags(sceneRow);
    return EditorGpuSceneFlags(renderFlags) |
           ((renderFlags & RenderInstanceSingleSampleStationaryShadow) != 0
                ? GpuSceneInstanceFlagSingleSampleShadow
                : 0u) |
           (scene.EvaluatesWorldOffset(sceneRow) ? 0u : GpuSceneInstanceFlagWorldOffsetOff);
}

// custom primitive data의 지금 값이 차지한 원소 수를 표시 비트로 옮긴다(58.3절).
uint32 PrimitiveDataFlags(const ElementRange& primitiveData) noexcept {
    static_assert((RenderMaxCustomPrimitiveData + 3) / 4 <= GpuSceneInstanceCustomDataMask,
                  "the element count must fit in its GPU Scene flag bits");
    return (primitiveData.count / 2u) << GpuSceneInstanceCustomDataShift;
}

// 첫 원소 + 1이다. 값이 없으면 0이다.
float PrimitiveDataLink(const ElementRange& primitiveData) noexcept {
    return primitiveData.count != 0 ? static_cast<float>(primitiveData.first + 1u) : 0.0f;
}

// actor 위치(상위 기준 상대)와 편집 Wireframe 색(42.5c절 RN6c — 정수값 float)이다.
shader::ShaderFloat4 ActorFloat4(const RenderScene& scene, uint32 sceneRow,
                                 const Vec3d& high) noexcept {
    const Vec3d actor = scene.ActorWorldPosition(sceneRow) - high;
    const Color wire = scene.WireframeColor(sceneRow);
    const uint32 packedWire =
        wire.r + wire.g * GpuSceneWireframeGreenScale + wire.b * GpuSceneWireframeBlueScale;
    return {static_cast<float>(actor.x), static_cast<float>(actor.y), static_cast<float>(actor.z),
            static_cast<float>(packedWire)};
}

// GPU 행 수의 상한이다: 설정과 장치 버퍼 크기 가운데 작은 쪽이다. 버퍼 끝의 한 행은 볼륨 라이트맵
// 행이다(30.6.10절).
uint32 MaxRowsOf(const GpuSceneDesc& desc) noexcept {
    if (desc.maxBufferElements == 0) {
        return desc.capacity;
    }

    const uint32 deviceRows = desc.maxBufferElements / GpuSceneInstanceFloat4Count;
    return math::Min(desc.capacity, deviceRows == 0 ? 0u : deviceRows - 1u);
}

// 묶음 테이블 하나의 원소 수 상한이다.
uint32 GroupTableElementsOf(const GpuSceneDesc& desc) noexcept {
    return desc.maxBufferElements == 0 ? NumericLimits<uint32>::Max() : desc.maxBufferElements;
}

// 바깥 행 값이 유한하고 bounds 크기가 음수가 아닌가다.
bool IsValidExternalEntry(const GpuSceneExternalEntry& entry) noexcept {
    const RenderLocalBounds& bounds = entry.localBounds;
    return entry.localToWorld.IsFinite() && entry.actorWorldPosition.IsFinite() &&
           bounds.center.IsFinite() && bounds.extent.IsFinite() &&
           math::IsFinite(bounds.sphereRadius) && bounds.extent.x >= 0.0 &&
           bounds.extent.y >= 0.0 && bounds.extent.z >= 0.0 && bounds.sphereRadius >= 0.0;
}

// 바깥 행 항목이다(PackGpuSceneEntry와 같은 배치 — 이전 변환은 현재, Wireframe 색은 흰색).
void PackExternalGpuSceneEntry(const GpuSceneExternalEntry& entry,
                               const ElementRange& primitiveData,
                               shader::ShaderFloat4* out) noexcept {
    const Vec3d high = GpuScenePositionHigh(entry.localToWorld.GetTranslation());
    const uint32 flags =
        (entry.localToWorld.Determinant() < 0.0 ? GpuSceneInstanceFlagNegativeDeterminant : 0u) |
        (entry.singleSampleStationaryShadow ? GpuSceneInstanceFlagSingleSampleShadow : 0u) |
        EditorGpuSceneFlags(entry.editorFlags) | PrimitiveDataFlags(primitiveData);
    out[GpuSceneCurrentPositionFloat4] = GpuScenePositionFloat4(high, static_cast<float>(flags));
    WriteGpuSceneMatrixColumns(entry.localToWorld, high, out + GpuSceneCurrentMatrixFloat4);
    out[GpuScenePreviousPositionFloat4] =
        GpuScenePositionFloat4(high, static_cast<float>(entry.localBounds.sphereRadius));
    WriteGpuSceneMatrixColumns(entry.localToWorld, high, out + GpuScenePreviousMatrixFloat4);
    out[GpuSceneBoundsCenterFloat4] = {static_cast<float>(entry.localBounds.center.x),
                                       static_cast<float>(entry.localBounds.center.y),
                                       static_cast<float>(entry.localBounds.center.z), 0.0f};
    out[GpuSceneBoundsExtentFloat4] = {static_cast<float>(entry.localBounds.extent.x),
                                       static_cast<float>(entry.localBounds.extent.y),
                                       static_cast<float>(entry.localBounds.extent.z), 0.0f};
    const Vec3d actor = entry.actorWorldPosition - high;
    const uint32 white =
        255u + 255u * GpuSceneWireframeGreenScale + 255u * GpuSceneWireframeBlueScale;
    out[GpuSceneActorFloat4] = {static_cast<float>(actor.x), static_cast<float>(actor.y),
                                static_cast<float>(actor.z), static_cast<float>(white)};
    // 바깥 행은 거리로 WPO를 끄지 않는다(53.5절).
    out[GpuSceneWorldOffsetFloat4] = {entry.worldOffsetExtent, 0.0f, 0.0f, 0.0f};
    out[GpuSceneBoundsPadFloat4] = {entry.worldOffsetExtent, 0.0f, 0.0f,
                                    PrimitiveDataLink(primitiveData)};
}

} // namespace

bool IsPolyteKind(RenderInstanceKind kind) noexcept {
    return kind != RenderInstanceKind::Particles;
}

uint32 PolyteRowOf(const RenderScene& scene, uint32 sceneRow,
                   const RenderMeshTable& meshes) noexcept {
    if (!IsPolyteKind(scene.Kind(sceneRow)) ||
        (scene.Flags(sceneRow) & RenderInstanceNoPolyte) != 0 ||
        scene.PolyteMaterialsOf(sceneRow) == PolyteMaterials::Unsupported) {
        return NoPolyteMesh;
    }

    const RenderMesh* mesh = meshes.Find(scene.Mesh(sceneRow));
    return mesh != nullptr ? mesh->polyteRow : NoPolyteMesh;
}

namespace {

// 인스턴스 행의 다음 행이 무엇인지 알리는 비트다(라이트맵 행, 굽기 전 라이트맵 행 — 없으면 0).
uint32 CompanionRowFlag(const RenderScene& scene, uint32 sceneRow) noexcept {
    if (scene.HasLightmap(sceneRow)) {
        return GpuSceneInstanceFlagLightmap;
    }

    return scene.UnbuiltLightmap(sceneRow).innerResolution != 0
               ? GpuSceneInstanceFlagUnbuiltLightmap
               : 0u;
}

// 부호를 뺀 표시 비트다.
uint32 PrimitiveGpuSceneFlags(const RenderScene& scene, uint32 sceneRow) noexcept {
    const bool cutsByMask = scene.PolyteMaterialsOf(sceneRow) == PolyteMaterials::Masked &&
                            (scene.Flags(sceneRow) & RenderInstancePolyteForceMasked) == 0;
    return InstanceGpuSceneFlags(scene, sceneRow) |
           (cutsByMask ? GpuSceneInstanceFlagPolyteMasked : 0u);
}

// WPO의 최대 변위와 끄는 거리의 제곱, Polyte 메시 행 + 1, 섹션의 첫 자리다.
shader::ShaderFloat4 WorldOffsetFloat4(const RenderScene& scene, uint32 sceneRow,
                                       const RenderMeshTable& meshes,
                                       const PolyteSectionTable* sections) noexcept {
    const uint32 polyteRow = PolyteRowOf(scene, sceneRow, meshes);
    const uint32 sectionStart =
        polyteRow != NoPolyteMesh && sections != nullptr ? sections->StartOf(sceneRow) : 0u;
    return {scene.WorldOffsetExtent(sceneRow),
            static_cast<float>(scene.WorldOffsetDisableDistanceSquared(sceneRow)),
            // 없으면(NoPolyteMesh) 더해서 0이 된다.
            static_cast<float>(polyteRow + 1u), static_cast<float>(sectionStart)};
}

shader::ShaderFloat4 BoundsPadFloat4(const RenderScene& scene, uint32 sceneRow,
                                     const RenderMeshTable& meshes,
                                     const ElementRange& primitiveData) noexcept {
    const RenderMesh* const mesh = meshes.Find(scene.Mesh(sceneRow));
    const uint32 attachments = mesh != nullptr ? mesh->polyteAttachments : 0u;
    // skin 헤더 자리가 없으면(NoSkinSlot) 더해서 0이 된다.
    return {scene.BoundsPad(sceneRow), static_cast<float>(scene.SkinSlot(sceneRow) + 1u),
            static_cast<float>(attachments), PrimitiveDataLink(primitiveData)};
}

} // namespace

void PackGpuSceneEntry(const RenderScene& scene, uint32 sceneRow, const RenderMeshTable& meshes,
                       shader::ShaderFloat4* out, const PolyteSectionTable* sections,
                       uint32 splineElement, const ElementRange& primitiveData) noexcept {
    const Mat4d& current = scene.LocalToWorld(sceneRow);
    const Mat4d& previous = scene.PreviousLocalToWorld(sceneRow);
    const Vec3d currentHigh = GpuScenePositionHigh(current.GetTranslation());
    const Vec3d previousHigh = GpuScenePositionHigh(previous.GetTranslation());
    if (scene.Kind(sceneRow) != RenderInstanceKind::Particles &&
        meshes.Find(scene.Mesh(sceneRow)) == nullptr) {
        platform::Fatal("GPU Scene entry for a live instance whose mesh is not live");
    }

    const RenderLocalBounds& bounds = scene.LocalBounds(sceneRow);

    // 표시 비트는 정수값 float다(21.7절 — denormal 손실 방지).
    const uint32 flags =
        (scene.NegativeDeterminant(sceneRow) ? GpuSceneInstanceFlagNegativeDeterminant : 0u) |
        CompanionRowFlag(scene, sceneRow) | PrimitiveGpuSceneFlags(scene, sceneRow) |
        PrimitiveDataFlags(primitiveData);
    out[GpuSceneCurrentPositionFloat4] =
        GpuScenePositionFloat4(currentHigh, static_cast<float>(flags));
    WriteGpuSceneMatrixColumns(current, currentHigh, out + GpuSceneCurrentMatrixFloat4);
    out[GpuScenePreviousPositionFloat4] =
        GpuScenePositionFloat4(previousHigh, static_cast<float>(bounds.sphereRadius));
    WriteGpuSceneMatrixColumns(previous, previousHigh, out + GpuScenePreviousMatrixFloat4);
    // per-instance random은 비 ISM이라 0이다(21.6.1절).
    out[GpuSceneBoundsCenterFloat4] = {static_cast<float>(bounds.center.x),
                                       static_cast<float>(bounds.center.y),
                                       static_cast<float>(bounds.center.z), 0.0f};
    out[GpuSceneBoundsExtentFloat4] = {
        static_cast<float>(bounds.extent.x), static_cast<float>(bounds.extent.y),
        static_cast<float>(bounds.extent.z),
        // 스플라인 메시는 −(곡선의 첫 원소 + 1)이다(56.3절).
        splineElement != NoSplineMeshElement ? -static_cast<float>(splineElement + 1u) : 0.0f};
    out[GpuSceneActorFloat4] = ActorFloat4(scene, sceneRow, currentHigh);
    out[GpuSceneWorldOffsetFloat4] = WorldOffsetFloat4(scene, sceneRow, meshes, sections);
    out[GpuSceneBoundsPadFloat4] = BoundsPadFloat4(scene, sceneRow, meshes, primitiveData);
}

namespace {

// 묶음 하나의 모든 자리가 같이 쓰는 값이다.
struct GroupEntryContext {
    const RenderInstanceGroup* group = nullptr;
    // 자리 0의 GPU 행이다.
    uint32 firstRow = 0;
    Mat4d current;
    Mat4d previous;
    Vec3d currentHigh;
    Vec3d previousHigh;
    // primitive가 지난 프레임과 같은 곳에 있는가다.
    bool isStill = false;
    bool isNegative = false;
    // 부호를 뺀 표시 비트다.
    uint32 flags = 0;
    // 자리마다 같은 float4다(칸 w의 자리 값은 0이다).
    shader::ShaderFloat4 boundsCenter;
    shader::ShaderFloat4 boundsExtent;
    shader::ShaderFloat4 actor;
    shader::ShaderFloat4 worldOffset;
    shader::ShaderFloat4 boundsPad;
    float sphereRadius = 0.0f;
};

GroupEntryContext MakeGroupContext(const RenderScene& scene, uint32 sceneRow,
                                   const GpuInstanceGroupRows& rows, const RenderMeshTable& meshes,
                                   const PolyteSectionTable* sections,
                                   const ElementRange& primitiveData) noexcept {
    GroupEntryContext context;
    context.group = scene.InstanceGroup(sceneRow);
    context.firstRow = rows.rows.first;
    context.current = scene.LocalToWorld(sceneRow);
    context.previous = scene.PreviousLocalToWorld(sceneRow);
    context.currentHigh = GpuScenePositionHigh(context.current.GetTranslation());
    context.previousHigh = GpuScenePositionHigh(context.previous.GetTranslation());
    context.isStill = context.current == context.previous;
    context.isNegative = scene.NegativeDeterminant(sceneRow);
    context.flags = PrimitiveGpuSceneFlags(scene, sceneRow) | PrimitiveDataFlags(primitiveData);
    const RenderLocalBounds& bounds = scene.LocalBounds(sceneRow);
    context.boundsCenter = GpuScenePositionFloat4(bounds.center, 0.0f);
    // 묶음 번호 + 1이다(0은 묶음이 아니다).
    context.boundsExtent =
        GpuScenePositionFloat4(bounds.extent, static_cast<float>(rows.number + 1u));
    context.sphereRadius = static_cast<float>(bounds.sphereRadius);
    context.actor = ActorFloat4(scene, sceneRow, context.currentHigh);
    context.worldOffset = WorldOffsetFloat4(scene, sceneRow, meshes, sections);
    context.boundsPad = BoundsPadFloat4(scene, sceneRow, meshes, primitiveData);
    return context;
}

void PackGroupEntry(const GroupEntryContext& context, uint32 slot,
                    shader::ShaderFloat4* out) noexcept {
    const RenderInstanceGroup& group = *context.group;
    const RenderInstanceMatrix& local = group.Local(slot);
    const Mat4d world = InstanceWorldMatrix(local, context.current);
    const bool isMoving = !context.isStill || group.IsMoving(slot);
    const Mat4d previous =
        isMoving ? InstanceWorldMatrix(group.PreviousLocal(slot), context.previous) : world;
    const bool isNegative = IsInstanceMirrored(local) != context.isNegative;
    const uint32 flags =
        context.flags | (isNegative ? GpuSceneInstanceFlagNegativeDeterminant : 0u);
    out[GpuSceneCurrentPositionFloat4] =
        GpuScenePositionFloat4(context.currentHigh, static_cast<float>(flags));
    WriteGpuSceneMatrixColumns(world, context.currentHigh, out + GpuSceneCurrentMatrixFloat4);
    out[GpuScenePreviousPositionFloat4] =
        GpuScenePositionFloat4(context.previousHigh, context.sphereRadius);
    WriteGpuSceneMatrixColumns(previous, context.previousHigh, out + GpuScenePreviousMatrixFloat4);
    out[GpuSceneBoundsCenterFloat4] = context.boundsCenter;
    out[GpuSceneBoundsCenterFloat4].w = group.Random(slot);
    out[GpuSceneBoundsExtentFloat4] = context.boundsExtent;
    out[GpuSceneActorFloat4] = context.actor;
    out[GpuSceneWorldOffsetFloat4] = context.worldOffset;
    out[GpuSceneBoundsPadFloat4] = context.boundsPad;
}

// 해제한 행이다: 빈 항목에 해제 표시를 단다(UE도 해제 행을 무효 값으로 지운다).
void PackFreeEntry(shader::ShaderFloat4* out) noexcept {
    for (uint32 float4 = 0; float4 < GpuSceneInstanceFloat4Count; ++float4) {
        out[float4] = {};
    }

    out[GpuSceneCurrentPositionFloat4].w = static_cast<float>(GpuSceneInstanceFlagFree);
}

// 묶음의 행 수는 chunk(자리 64개)의 배수다.
uint32 RoundToChunks(uint64 slots, uint32 maxRows) noexcept {
    const uint64 rounded =
        (slots + InstanceChunkSlots - 1) / InstanceChunkSlots * InstanceChunkSlots;
    return static_cast<uint32>(math::Min<uint64>(rounded, maxRows));
}

// 새로 잡을 때 먼저 시도하는 행 수다. 늘리는 묶음은 여유를 절반 둔다(하나씩 더하는 비용이 분할
// 상환 O(1)이다).
uint32 PreferredRows(uint32 slots, bool isGrowing, uint32 maxRows) noexcept {
    return RoundToChunks(isGrowing ? uint64{slots} * 3 / 2 : slots, maxRows);
}

// 모든 자리가 바뀐 묶음의 구간이 필요한 크기의 이 배수를 넘으면 줄여 잡는다.
constexpr uint64 GroupShrinkFactor = 4;

// 항목 채우기를 나누는 단위(행)다.
constexpr usize PackBatchRows = 1024;

// 업로드 자료의 용량이 이보다 크고(1 MB) 쓸 크기의 네 배를 넘으면 메모리를 돌려준다.
constexpr usize LargeUploadFloat4 = 65536;

uint32 ElementsPerSlot(const RenderInstanceGroup& group) noexcept {
    return (group.Values().customDataCount + 3) / 4;
}

// 묶음이 아닌 장면 행이 쓰는 GPU 행 수다. 라이트맵 행이나 굽기 전 라이트맵 행은 인스턴스 행의 바로
// 다음이다.
uint32 InstanceRowsNeeded(const RenderScene& scene, uint32 sceneRow) noexcept {
    return CompanionRowFlag(scene, sceneRow) != 0 ? 2u : 1u;
}

shader::ShaderFloat4 LightmapRowFloat4(const Vec4& value) noexcept {
    return {value.x, value.y, value.z, value.w};
}

} // namespace

void PackGpuSceneLightmapRow(const RenderStaticLightingDesc& lighting,
                             const RenderLightmapAtlasDesc& atlas,
                             shader::ShaderFloat4* out) noexcept {
    for (uint32 float4 = 0; float4 < GpuSceneInstanceFloat4Count; ++float4) {
        out[float4] = {};
    }

    const uint32 header = lighting.shadowChannelMask |
                          (atlas.highQuality ? GpuSceneLightmapHighQualityBit : 0u) |
                          (atlas.skyOcclusion.IsNull() ? 0u : GpuSceneLightmapSkyOcclusionBit);
    out[GpuSceneLightmapHeaderFloat4] = {
        static_cast<float>(header), static_cast<float>(atlas.width),
        static_cast<float>(atlas.height), static_cast<float>(GpuSceneInstanceFlagFree)};
    out[GpuSceneLightmapCoordinateFloat4] = LightmapRowFloat4(lighting.coordinateScaleBias);
    for (uint32 index = 0; index < RenderLightmapCoefficientCount; ++index) {
        out[GpuSceneLightmapScaleFloat4 + index] = LightmapRowFloat4(lighting.scaleVectors[index]);
        out[GpuSceneLightmapAddFloat4 + index] = LightmapRowFloat4(lighting.addVectors[index]);
    }

    out[GpuSceneLightmapPenumbraFloat4] = LightmapRowFloat4(lighting.invUniformPenumbraSize);
    static_assert(RenderIdIndexLimit <= (1u << 24), "the atlas index must be exact in a float");
    out[GpuSceneLightmapMeshFloat4] = {static_cast<float>(lighting.texCoordIndex),
                                       static_cast<float>(lighting.atlas.slot.index), 0.0f, 0.0f};
}

void PackGpuSceneUnbuiltLightmapRow(const RenderUnbuiltLightmapDesc& lightmap,
                                    shader::ShaderFloat4* out) noexcept {
    PackFreeEntry(out);
    const float resolution = static_cast<float>(lightmap.innerResolution);
    out[GpuSceneLightmapCoordinateFloat4] = {resolution, resolution, 0.0f, 0.0f};
    out[GpuSceneLightmapMeshFloat4] = {static_cast<float>(lightmap.texCoordIndex),
                                       static_cast<float>(static_cast<uint32>(lightmap.mark)), 0.0f,
                                       0.0f};
}

void PackGpuSceneVolumeLightmapRow(const VolumeLightmapGrid& grid,
                                   const VolumeLightmapLayout& layout,
                                   shader::ShaderFloat4* out) noexcept {
    for (uint32 float4 = 0; float4 < GpuSceneInstanceFloat4Count; ++float4) {
        out[float4] = {};
    }

    const Box<double>& bounds = grid.bounds;
    const Vec3d high = GpuScenePositionHigh(bounds.min);
    out[GpuSceneVolumeLightmapOriginHighFloat4] =
        GpuScenePositionFloat4(high, static_cast<float>(GpuSceneInstanceFlagFree));
    out[GpuSceneVolumeLightmapOriginLowFloat4] =
        GpuScenePositionFloat4(bounds.min - high, static_cast<float>(layout.brickSize));
    const IntVec3& cells = grid.dimensions;
    const Vec3d size = bounds.max - bounds.min;
    out[GpuSceneVolumeLightmapCellsFloat4] = {
        static_cast<float>(cells.x / size.x), static_cast<float>(cells.y / size.y),
        static_cast<float>(cells.z / size.z), static_cast<float>(layout.IndirectionFirstZ())};
    const IntVec3 layer = layout.LayerSize();
    out[GpuSceneVolumeLightmapIndirectionFloat4] = {
        static_cast<float>(cells.x), static_cast<float>(cells.y), static_cast<float>(cells.z),
        static_cast<float>(layer.z)};
    const IntVec3 stack = layout.StackSize();
    out[GpuSceneVolumeLightmapTexelFloat4] = {
        1.0f / static_cast<float>(stack.x), 1.0f / static_cast<float>(stack.y),
        1.0f / static_cast<float>(stack.z), 1.0f / static_cast<float>(layer.z)};
    out[GpuSceneVolumeLightmapStackFloat4] = {static_cast<float>(stack.x),
                                              static_cast<float>(stack.y), 0.0f, 0.0f};
}

GpuScene::GpuScene(Allocator& allocator, const GpuSceneDesc& desc) noexcept
    : allocator_(&allocator), maxRows_(MaxRowsOf(desc)), growthRows_(desc.growthRows),
      rows_(allocator, math::Min(maxRows_, growthRows_), desc.frameSlots), gpuRowOf_(allocator),
      sceneRowOf_(allocator), groups_(allocator, GroupTableElementsOf(desc), desc.frameSlots),
      primitiveData_(allocator), waiting_(allocator), touched_(allocator), uploadSpans_(allocator),
      ranges_(allocator), data_(allocator), externals_(allocator), freeExternals_(allocator),
      externalDirty_(allocator), externalReleases_(allocator) {
    if (desc.capacity == 0 || desc.growthRows == 0 || desc.frameSlots < MinFrameSlots ||
        desc.frameSlots > MaxFrameSlots) {
        platform::Fatal("GpuSceneDesc needs a capacity, growth rows and frameSlots in "
                        "MinFrameSlots..MaxFrameSlots");
    }
}

void GpuScene::AdoptBufferRows() noexcept {
    if (bufferRows_ <= rows_.Capacity()) {
        return;
    }

    // 새 버퍼에는 옛 버퍼의 행이 그대로 있다(SetBufferRows의 계약). 다시 올리지 않는다.
    rows_.RaiseCapacity(math::Min(bufferRows_, maxRows_));
}

uint32 GpuScene::GrownRows(uint64 needed) const noexcept {
    const uint64 capacity = rows_.Capacity();
    const uint64 rows = math::Max(needed, capacity + capacity / 2);
    const uint64 rounded = (rows + growthRows_ - 1) / growthRows_ * growthRows_;
    return static_cast<uint32>(math::Min<uint64>(rounded, maxRows_));
}

bool GpuScene::MakeRoom(uint32 count) noexcept {
    if (rows_.CanTake(count)) {
        return true;
    }

    if (bufferRows_ != 0 || rows_.Capacity() == maxRows_) {
        return false;
    }

    // 버퍼를 아직 만들지 않았다. 늘려도 다시 올릴 것이 없다.
    rows_.RaiseCapacity(GrownRows(uint64{rows_.Capacity()} + count));
    return rows_.CanTake(count);
}

uint32 GpuScene::TakeRows(uint32 count, uint32 owner) noexcept {
    // MakeRoom이 참이고 Reserve가 자리를 잡은 뒤에만 부른다.
    const uint32 first = rows_.Take(count);
    while (sceneRowOf_.Size() < rows_.HighWater()) {
        (void)sceneRowOf_.TryPushBack(NoGpuSceneRow);
    }

    for (uint32 row = first; row < first + count; ++row) {
        sceneRowOf_[row] = owner;
    }

    return first;
}

void GpuScene::Quarantine(const ElementRange& range, uint64 frame) noexcept {
    for (uint32 row = range.first; row < range.first + range.count; ++row) {
        sceneRowOf_[row] = NoGpuSceneRow;
    }

    rows_.Release(range, frame);
    (void)uploadSpans_.TryPushBack(range);
}

void GpuScene::ReleaseSceneRow(uint32 sceneRow, uint64 frame) noexcept {
    if (gpuRowOf_[sceneRow] != NoGpuSceneRow) {
        Quarantine(ElementRange{gpuRowOf_[sceneRow], InstanceRowCount(sceneRow)}, frame);
        gpuRowOf_[sceneRow] = NoGpuSceneRow;
        groups_.RemoveSpline(sceneRow, frame);
    }

    if (const GpuInstanceGroupRows* group = groups_.Find(sceneRow); group != nullptr) {
        Quarantine(group->rows, frame);
        groups_.Remove(sceneRow, frame);
    }

    groups_.RemovePrimitiveData(primitiveData_[sceneRow], frame);
}

ElementRange GpuScene::PrimitiveDataOf(uint32 sceneRow) const noexcept {
    return sceneRow < primitiveData_.Size() ? primitiveData_[sceneRow] : ElementRange{};
}

void GpuScene::WaitFor(uint32 sceneRow) noexcept {
    // 자리는 Reserve가 touched_만큼 잡았다.
    if (waiting_.IsEmpty() || waiting_.Last() != sceneRow) {
        (void)waiting_.TryPushBack(sceneRow);
    }
}

bool GpuScene::PlacePrimitiveData(const RenderScene& scene, uint32 sceneRow,
                                  uint64 frame) noexcept {
    const RowCustomPrimitiveData* data = scene.CustomPrimitiveData(sceneRow);
    ElementRange& held = primitiveData_[sceneRow];
    const GpuInstanceGroups::PrimitiveDataPlacement placement =
        groups_.PlacePrimitiveData(data, frame, held);
    if (placement == GpuInstanceGroups::PrimitiveDataPlacement::Full) {
        groupTablesFull_ = true;
        WaitFor(sceneRow);
    }

    groups_.WritePrimitiveData(data, held);
    return placement == GpuInstanceGroups::PrimitiveDataPlacement::Moved;
}

void GpuScene::PlaceExternalRow(ExternalRow& external, uint64 frame) noexcept {
    const RowCustomPrimitiveData* data =
        external.primitiveData.IsEmpty() ? nullptr : &external.primitiveData;
    if (groups_.PlacePrimitiveData(data, frame, external.primitiveDataElements) ==
        GpuInstanceGroups::PrimitiveDataPlacement::Full) {
        groupTablesFull_ = true;
        externalDataWaits_ = true;
    }

    groups_.WritePrimitiveData(data, external.primitiveDataElements);
    (void)uploadSpans_.TryPushBack(ElementRange{external.gpuRow, 1});
}

uint32 GpuScene::InstanceRowCount(uint32 sceneRow) const noexcept {
    const uint32 gpuRow = GpuRowOf(sceneRow);
    if (gpuRow == NoGpuSceneRow) {
        return 0;
    }

    return gpuRow + 1 < sceneRowOf_.Size() && sceneRowOf_[gpuRow + 1] == sceneRow ? 2u : 1u;
}

uint32 GpuScene::ExternalIndexOf(uint32 gpuRow) const noexcept {
    if (gpuRow >= sceneRowOf_.Size()) {
        return NoGpuSceneRow;
    }

    const uint32 value = sceneRowOf_[gpuRow];
    if (value == NoGpuSceneRow || (value & ExternalGpuSceneRowBit) == 0) {
        return NoGpuSceneRow;
    }

    return value & ~ExternalGpuSceneRowBit;
}

bool GpuScene::IsLiveExternal(uint32 gpuRow, uint32 index) const noexcept {
    // 놓은 번호는 바로 다시 쓰므로 격리 전 옛 GPU 행도 그 번호를 가리킬 수 있다 — 번호의 GPU 행이
    // 같아야 한다.
    return index != NoGpuSceneRow && externals_[index].live && externals_[index].gpuRow == gpuRow;
}

Result<uint32> GpuScene::AcquireExternalRow(const GpuSceneExternalEntry& entry) noexcept {
    if (!IsValidExternalEntry(entry)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    AdoptBufferRows();
    // 자리를 먼저 모두 확보한다(놓기는 할당 없이 externalReleases_에 넣는다).
    const usize slots = externals_.Size() + (freeExternals_.IsEmpty() ? 1u : 0u);
    Result<void> reserved = Result<void>::Success();
    const auto ensure = [&reserved](auto& values, usize capacity) noexcept {
        if (reserved) {
            reserved = values.TryEnsureCapacity(capacity);
        }
    };
    ensure(externals_, slots);
    ensure(sceneRowOf_, rows_.HighWater() + usize{1});
    ensure(externalDirty_, externalDirty_.Size() + 1);
    ensure(externalReleases_, externalReleases_.Size() + externalLive_ + usize{1});
    ensure(freeExternals_, slots);
    if (reserved) {
        reserved = rows_.Reserve(1, 0);
    }

    if (!reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (!MakeRoom(1)) {
        ++externalMissingRows_;
        return Result<uint32>::Failure(CanGrow() ? ErrorCode::NotReady
                                                 : ErrorCode::CapacityExceeded);
    }

    uint32 index = 0;
    if (!freeExternals_.IsEmpty()) {
        index = freeExternals_.TryPopBack().Value();
    } else {
        (void)externals_.TryPushBack(ExternalRow{});
        index = static_cast<uint32>(externals_.Size() - 1);
    }

    const uint32 gpuRow = TakeRows(1, ExternalGpuSceneRowBit | index);
    ExternalRow& external = externals_[index];
    external.gpuRow = gpuRow;
    external.live = true;
    SetExternalEntry(external, entry);
    ++externalLive_;
    (void)externalDirty_.TryPushBack(gpuRow);
    return Result<uint32>::Success(gpuRow);
}

Result<void> GpuScene::UpdateExternalRow(uint32 row, const GpuSceneExternalEntry& entry) noexcept {
    const uint32 index = ExternalIndexOf(row);
    if (!IsLiveExternal(row, index) || !IsValidExternalEntry(entry)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = externalDirty_.TryEnsureCapacity(externalDirty_.Size() + 1); !reserved) {
        return reserved;
    }

    SetExternalEntry(externals_[index], entry);
    (void)externalDirty_.TryPushBack(row);
    return Result<void>::Success();
}

void GpuScene::ListWaitingExternals() noexcept {
    if (!externalDataWaits_) {
        return;
    }

    externalDataWaits_ = false;
    for (const ExternalRow& external : externals_) {
        const bool waits =
            external.live && GpuInstanceGroups::PrimitiveDataElements(&external.primitiveData) >
                                 external.primitiveDataElements.count;
        if (waits && !externalDirty_.TryPushBack(external.gpuRow)) {
            // 다음 Update가 다시 본다.
            externalDataWaits_ = true;
        }
    }
}

void GpuScene::SetExternalEntry(ExternalRow& external,
                                const GpuSceneExternalEntry& entry) noexcept {
    external.entry = entry;
    external.entry.customPrimitiveData = {};
    external.primitiveData.Reset(entry.customPrimitiveData, lastFrame_);
}

void GpuScene::ReleaseExternalRow(uint32 row) noexcept {
    const uint32 index = ExternalIndexOf(row);
    if (!IsLiveExternal(row, index)) {
        return;
    }

    // 번호는 바로 다시 쓰고, GPU 행은 다음 Update가 격리한다(그때까지 sceneRowOf_ 값이 남아 다른
    // 잡기가 그 행을 받지 않는다 — 놓은 번호를 가리키지만 live가 거짓이다).
    externals_[index].live = false;
    --externalLive_;
    (void)externalReleases_.TryPushBack(row);
    (void)freeExternals_.TryPushBack(index);
}

Result<void> GpuScene::CollectTouched(const RenderScene& scene) noexcept {
    const Span<const uint32> dirty = scene.DirtyRows();
    const usize rows = scene.RowCount();
    touched_.Clear();
    if (auto reserved = touched_.TryEnsureCapacity(resync_ ? rows : waiting_.Size() + dirty.Size());
        !reserved) {
        return reserved;
    }

    if (resync_) {
        for (uint32 row = 0; row < rows; ++row) {
            if (scene.IsRowAlive(row)) {
                (void)touched_.TryPushBack(TouchedRow{row, true});
            }
        }

        return Result<void>::Success();
    }

    // 둘 다 오름차순이다.
    usize waitAt = 0;
    usize dirtyAt = 0;
    while (waitAt < waiting_.Size() || dirtyAt < dirty.Size()) {
        TouchedRow row;
        if (dirtyAt == dirty.Size() ||
            (waitAt < waiting_.Size() && waiting_[waitAt] < dirty[dirtyAt])) {
            row.sceneRow = waiting_[waitAt++];
        } else {
            row.sceneRow = dirty[dirtyAt++];
            row.isDirty = true;
            waitAt += waitAt < waiting_.Size() && waiting_[waitAt] == row.sceneRow ? 1u : 0u;
        }

        if (scene.IsRowAlive(row.sceneRow)) {
            (void)touched_.TryPushBack(row);
        }
    }

    return Result<void>::Success();
}

bool GpuScene::HasAllRows(const RenderScene& scene, uint32 sceneRow) const noexcept {
    // custom primitive data의 자리를 받지 못한 물체는 모자란 값으로 그린다.
    if (GpuInstanceGroups::PrimitiveDataElements(scene.CustomPrimitiveData(sceneRow)) >
        PrimitiveDataOf(sceneRow).count) {
        return false;
    }

    const RenderInstanceGroup* group = scene.InstanceGroup(sceneRow);
    if (group == nullptr) {
        return GpuRowOf(sceneRow) != NoGpuSceneRow;
    }

    // custom data 구간을 다시 받지 못한 동안에는 옛 값으로 그린다. 다 받은 것이 아니다.
    const GpuInstanceGroupRows* held = groups_.Find(sceneRow);
    return held != nullptr && held->rows.count >= group->SlotCount() &&
           held->customDataCount == group->Values().customDataCount;
}

bool GpuScene::HoldsGroup(const RenderInstanceGroup& group, const GpuInstanceGroupRows& held,
                          uint64 frame) const noexcept {
    const uint32 slots = group.SlotCount();
    if (held.rows.count < slots || held.customDataCount != group.Values().customDataCount) {
        return false;
    }

    // 자리가 크게 준 묶음은 모든 자리를 다시 올리는 김에 줄여 잡는다.
    return (!resync_ && !group.AllChanged(frame)) ||
           held.rows.count <= RoundToChunks(slots, maxRows_) * GroupShrinkFactor;
}

GpuScene::UpdateBounds GpuScene::BoundsOf(const RenderScene& scene) const noexcept {
    UpdateBounds bounds;
    const auto release = [&](uint32 row) noexcept {
        if (row >= gpuRowOf_.Size()) {
            return;
        }

        const GpuInstanceGroupRows* group = groups_.Find(row);
        const uint32 count = group != nullptr ? group->rows.count : InstanceRowCount(row);
        bounds.releases += count != 0 ? 1u : 0u;
        bounds.spans += count != 0 ? 1u : 0u;
        bounds.uploadRows += count;
        bounds.groups.removed += group != nullptr ? 1u : 0u;
        bounds.groups.splinesRemoved +=
            groups_.SplineElementOf(row) != NoSplineMeshElement ? 1u : 0u;
        bounds.groups.primitiveDataRemoved += primitiveData_[row].count != 0 ? 1u : 0u;
    };
    // 행이 새 자리를 잡거나 가진 자리를 놓으면 참이다. 자리를 잃은 행(isReplaced)은 늘 새로
    // 잡는다.
    const auto placePrimitiveData = [&bounds](const RowCustomPrimitiveData* data, uint32 held,
                                              bool isReplaced) noexcept {
        const uint32 needed = GpuInstanceGroups::PrimitiveDataElements(data);
        bounds.groups.writes += needed != 0 ? 1u : 0u;
        const bool moves = needed != 0 ? isReplaced || held < needed : held != 0;
        if (moves) {
            bounds.groups.primitiveDataPlaced += needed != 0 ? 1u : 0u;
            bounds.groups.primitiveDataElements += needed;
            bounds.groups.primitiveDataRemoved += held != 0 ? 1u : 0u;
        }

        return moves;
    };
    const auto placeExternal = [&](const ExternalRow& external) noexcept {
        const RowCustomPrimitiveData& data = external.primitiveData;
        (void)placePrimitiveData(data.IsEmpty() ? nullptr : &data,
                                 external.primitiveDataElements.count, false);
    };
    if (resync_) {
        for (uint32 row = 0; row < gpuRowOf_.Size(); ++row) {
            release(row);
        }

        bounds.spans += externals_.Size();
        bounds.uploadRows += externals_.Size();
        for (const ExternalRow& external : externals_) {
            placeExternal(external);
        }
    } else {
        for (const uint32 row : scene.RemovedRows()) {
            release(row);
        }

        bounds.spans += externalDirty_.Size();
        bounds.uploadRows += externalDirty_.Size();
        for (const uint32 gpuRow : externalDirty_) {
            if (const uint32 index = ExternalIndexOf(gpuRow); IsLiveExternal(gpuRow, index)) {
                placeExternal(externals_[index]);
            }
        }
    }

    bounds.groups.primitiveDataRemoved += externalReleases_.Size();
    bounds.releases += externalReleases_.Size();
    bounds.spans += externalReleases_.Size();
    bounds.uploadRows += externalReleases_.Size();
    // 둘 다 오름차순이다.
    const Span<const uint32> removed = scene.RemovedRows();
    usize removedAt = 0;
    for (const TouchedRow& touched : touched_) {
        const uint32 row = touched.sceneRow;
        while (removedAt < removed.Size() && removed[removedAt] < row) {
            ++removedAt;
        }

        // 지우고 같은 번호로 다시 추가한 행은 옛 구간을 먼저 놓는다.
        const bool isAddedAgain = removedAt < removed.Size() && removed[removedAt] == row;
        const RenderInstanceGroup* group = scene.InstanceGroup(row);
        if (group == nullptr) {
            const uint32 needed = InstanceRowsNeeded(scene, row);
            ++bounds.takes;
            bounds.takenRows += needed;
            ++bounds.spans;
            bounds.uploadRows += needed;
            // 자리가 모자란 행은 옛 구간을 놓고 새로 잡는다.
            const uint32 held = isAddedAgain ? 0u : InstanceRowCount(row);
            const bool isMoved = MustMoveInstance(held, needed);
            if (isMoved) {
                release(row);
            }

            (void)placePrimitiveData(scene.CustomPrimitiveData(row), PrimitiveDataOf(row).count,
                                     resync_ || isAddedAgain || isMoved);

            if (scene.SplineMesh(row) != nullptr) {
                const bool hasElements =
                    !isAddedAgain && groups_.SplineElementOf(row) != NoSplineMeshElement;
                bounds.groups.splinesPlaced += resync_ || isMoved || !hasElements ? 1u : 0u;
                ++bounds.groups.writes;
            }

            continue;
        }

        const uint64 frame = scene.LastFrame();
        const GpuInstanceGroupRows* held = isAddedAgain ? nullptr : groups_.Find(row);
        if (group->SlotCount() == 0 && held != nullptr) {
            release(row);
        }

        // 자리가 바뀌면 묶음의 모든 행이 새 자리를 가리켜야 한다.
        const bool relinks = placePrimitiveData(
            scene.CustomPrimitiveData(row), PrimitiveDataOf(row).count, resync_ || isAddedAgain);
        if (held != nullptr && HoldsGroup(*group, *held, frame)) {
            const bool whole = resync_ || relinks || group->AllChanged(frame);
            const usize changed = whole ? 1u : group->ChangedSlots(frame).Size();
            bounds.spans += changed;
            bounds.uploadRows += whole ? held->rows.count : changed;
            bounds.groups.writes += changed + 1;
            continue;
        }

        // 묶음을 둘 곳이 없으면 그대로 둔 custom primitive data의 자리도 놓는다.
        bounds.groups.primitiveDataRemoved += !relinks && PrimitiveDataOf(row).count != 0 ? 1u : 0u;
        const uint32 rows = PreferredRows(group->SlotCount(), held != nullptr, maxRows_);
        // 옛 구간을 놓고 새 구간을 잡거나, 옛 구간에 남아 바뀐 자리만 올린다.
        const usize changed = held != nullptr ? group->ChangedSlots(frame).Size() : 0u;
        ++bounds.takes;
        bounds.takenRows += rows;
        bounds.releases += held != nullptr ? 1u : 0u;
        bounds.spans += 2 + changed;
        bounds.uploadRows += rows + (held != nullptr ? held->rows.count : 0u);
        ++bounds.groups.placed;
        bounds.groups.customElements += usize{rows} * ElementsPerSlot(*group);
        bounds.groups.removed += held != nullptr ? 1u : 0u;
        bounds.groups.writes += changed + 2;
    }

    return bounds;
}

Result<void> GpuScene::Reserve(const RenderScene& scene, const UpdateBounds& bounds) noexcept {
    const usize sceneRows = scene.RowCount();
    // 가장 낮은 빈 구간부터 주므로 끝은 지금 끝 + 새로 줄 행 수를 넘지 않는다.
    const uint64 lastRow = math::Min<uint64>(rows_.HighWater() + bounds.takenRows, maxRows_);
    const uint64 uploadRows = math::Min(bounds.uploadRows, lastRow);
    Result<void> reserved = rows_.Reserve(bounds.takes, bounds.releases);
    if (reserved) {
        reserved = groups_.Reserve(sceneRows, bounds.groups);
    }

    const auto ensure = [&reserved](auto& values, usize capacity) noexcept {
        if (reserved) {
            reserved = values.TryEnsureCapacity(capacity);
        }
    };
    ensure(gpuRowOf_, sceneRows);
    ensure(primitiveData_, sceneRows);
    ensure(sceneRowOf_, static_cast<usize>(lastRow));
    ensure(waiting_, touched_.Size());
    ensure(uploadSpans_, bounds.spans);
    ensure(ranges_, bounds.spans);
    const usize uploadFloat4 = static_cast<usize>(uploadRows) * GpuSceneInstanceFloat4Count;
    if (data_.Capacity() > LargeUploadFloat4 && data_.Capacity() / 4 > uploadFloat4) {
        // 실패하면 큰 용량을 그대로 쓴다.
        (void)data_.TryShrinkSlack();
    }

    ensure(data_, uploadFloat4);
    return reserved;
}

void GpuScene::ResyncRows(const RenderScene& scene, uint64 frame) noexcept {
    // 이 프레임에 지우고 같은 번호로 다시 추가한 행도 다른 자리를 받는다.
    for (const uint32 row : scene.RemovedRows()) {
        ReleaseSceneRow(row, frame);
    }

    // 직전 갱신의 제거·변경 목록을 잃었을 수 있다. 살아 있지 않거나 종류가 바뀐 행의 자리를 놓는다.
    // 남은 행은 touched_에 있어 모두 다시 올린다.
    for (uint32 row = 0; row < gpuRowOf_.Size(); ++row) {
        const bool isGroup = scene.InstanceGroup(row) != nullptr;
        const bool isSpline = scene.SplineMesh(row) != nullptr;
        const bool hasSpline = groups_.SplineElementOf(row) != NoSplineMeshElement;
        if (!scene.IsRowAlive(row) || (gpuRowOf_[row] != NoGpuSceneRow && isSpline != hasSpline) ||
            (isGroup && gpuRowOf_[row] != NoGpuSceneRow) ||
            (!isGroup && groups_.Find(row) != nullptr)) {
            ReleaseSceneRow(row, frame);
        }
    }

    for (ExternalRow& external : externals_) {
        if (external.live) {
            PlaceExternalRow(external, frame);
        }
    }
}

bool GpuScene::MustMoveInstance(uint32 held, uint32 needed) const noexcept {
    return held != 0 && (resync_ ? held != needed : held < needed);
}

void GpuScene::PlaceInstance(const RenderScene& scene, uint32 sceneRow, bool isDirty,
                             uint64 frame) noexcept {
    const uint32 needed = InstanceRowsNeeded(scene, sceneRow);
    const uint32 held = InstanceRowCount(sceneRow);
    if (MustMoveInstance(held, needed)) {
        ReleaseSceneRow(sceneRow, frame);
    }

    // 라이트맵이 없어져도 두 행을 그대로 둔다. LOD마다 라이트맵이 있고 없는 물체가 LOD를 바꿀
    // 때마다 자리를 옮기지 않는다(53.14.5절). 인스턴스 행이 다음 행을 가리키지 않으므로 남은 행은
    // 읽지 않는다. 라이트맵 행은 값이 바뀐 프레임에만 함께 올린다.
    const bool isLightingChanged = scene.StaticLightingFrame(sceneRow) == scene.LastFrame();
    uint32 uploadRows = resync_ || isLightingChanged ? needed : 1u;
    if (gpuRowOf_[sceneRow] == NoGpuSceneRow) {
        // 곡선 자리가 없는 스플라인 메시를 곧은 메시로 그리지 않는다. 행과 자리를 함께 잡는다.
        const bool isSpline = scene.SplineMesh(sceneRow) != nullptr;
        const bool tableFull = isSpline && !groups_.CanPlaceSpline();
        if (tableFull || !MakeRoom(needed)) {
            // 장면에 남되 그리지 않고 다음 프레임에 다시 본다.
            WaitFor(sceneRow);
            groupTablesFull_ = groupTablesFull_ || tableFull;
            missingRows_ += tableFull ? 0u : needed;
            return;
        }

        gpuRowOf_[sceneRow] = TakeRows(needed, sceneRow);
        if (isSpline) {
            groups_.PlaceSpline(sceneRow);
        }

        isDirty = true;
        uploadRows = needed;
    }

    const bool isLinkChanged = PlacePrimitiveData(scene, sceneRow, frame);
    if (isDirty || isLinkChanged) {
        groups_.WriteSpline(scene, sceneRow);
        (void)uploadSpans_.TryPushBack(ElementRange{gpuRowOf_[sceneRow], uploadRows});
    }
}

void GpuScene::PlaceGroup(const RenderScene& scene, uint32 sceneRow, uint64 frame) noexcept {
    const RenderInstanceGroup& group = *scene.InstanceGroup(sceneRow);
    const uint32 slots = group.SlotCount();
    if (slots == 0) {
        ReleaseSceneRow(sceneRow, frame);
        return;
    }

    // 바뀐 자리는 장면을 적용한 프레임의 것이다.
    const uint64 sceneFrame = scene.LastFrame();
    const GpuInstanceGroupRows* held = groups_.Find(sceneRow);
    bool whole = resync_ || group.AllChanged(sceneFrame);
    if (held == nullptr || !HoldsGroup(group, *held, sceneFrame)) {
        const uint32 perSlot = ElementsPerSlot(group);
        // 버퍼가 더 늘 수 없으면 여유를 두지 않는다. 남은 행을 다른 묶음에 남긴다.
        const uint32 sizes[] = {PreferredRows(slots, held != nullptr && CanGrow(), maxRows_),
                                slots};
        bool placed = false;
        for (const uint32 size : sizes) {
            const uint64 custom = uint64{size} * perSlot;
            if (size < slots || custom > NumericLimits<uint32>::Max() ||
                !groups_.CanPlace(held == nullptr, static_cast<uint32>(custom)) ||
                !MakeRoom(size)) {
                continue;
            }

            if (held != nullptr) {
                Quarantine(held->rows, frame);
            }

            groups_.Place(sceneRow, ElementRange{TakeRows(size, sceneRow), size},
                          group.Values().customDataCount, frame);
            placed = true;
            break;
        }

        // 줄여 잡을 곳이 없으면 지금 구간을 그대로 쓴다.
        const bool fits = held != nullptr && held->rows.count >= slots &&
                          held->customDataCount == group.Values().customDataCount;
        if (!placed && !fits) {
            WaitFor(sceneRow);
            const bool tablesFull = uint64{slots} * perSlot > NumericLimits<uint32>::Max() ||
                                    !groups_.CanPlace(held == nullptr, slots * perSlot);
            groupTablesFull_ = groupTablesFull_ || tablesFull;
            // 상한보다 큰 묶음은 버퍼를 늘려도 들어가지 않는다.
            const bool tooLarge = slots > maxRows_;
            missingRows_ += tablesFull ? 0u : RoundToChunks(slots, NumericLimits<uint32>::Max());
            oversizedRows_ +=
                tooLarge && !tablesFull ? RoundToChunks(slots, NumericLimits<uint32>::Max()) : 0u;
            // 버퍼가 곧 늘면 옛 구간으로 계속 그린다. 아니면 일부만 그리지 않는다.
            if (held == nullptr || tablesFull || tooLarge || !CanGrow()) {
                ReleaseSceneRow(sceneRow, frame);
                return;
            }
        }

        whole = whole || placed;
        held = groups_.Find(sceneRow);
    }

    // 자리가 바뀌면 묶음의 모든 행이 새 자리를 가리켜야 한다.
    whole = PlacePrimitiveData(scene, sceneRow, frame) || whole;
    groups_.WriteValues(scene, sceneRow);
    if (whole) {
        (void)uploadSpans_.TryPushBack(held->rows);
        groups_.WriteCustom(group, sceneRow, 0, math::Min(slots, held->rows.count));
        return;
    }

    for (const uint32 slot : group.ChangedSlots(sceneFrame)) {
        if (slot < held->rows.count) {
            (void)uploadSpans_.TryPushBack(ElementRange{held->rows.first + slot, 1});
            groups_.WriteCustom(group, sceneRow, slot, 1);
        }
    }
}

void GpuScene::PlanGrowth() noexcept {
    wantedRows_ = rows_.Capacity();
    const uint64 missing = missingRows_ - oversizedRows_ + externalMissingRows_;
    externalMissingRows_ = 0;
    if (bufferRows_ == 0 || (missing == 0 && rows_.FreeCount() >= rows_.Capacity() / 8)) {
        return;
    }

    // 모자란 행이 지금 끝 뒤에 이어서 들어가는 크기다(빈 행이 흩어져 있어도 들어간다).
    wantedRows_ = GrownRows(missing != 0 ? rows_.Capacity() + missing : 0u);
}

void GpuScene::ReportShortage() noexcept {
    // 버퍼가 늘 수 있는 프레임에도 센 값을 지우지 않는다. 늘리기를 다시 해 볼 때마다 같은 Error를
    // 내지 않는다.
    const bool isShort = missingRows_ != 0 && (oversizedRows_ != 0 || !CanGrow());
    if (isShort && missingRows_ != reportedMissingRows_) {
        Log::Error(LogRenderer,
                   "GPU Scene is full: {Waiting} instances or groups wait for {Rows} more rows "
                   "({Free} of {Capacity} free; raise render.gpu_scene.max_instances, now at most "
                   "{Maximum})",
                   static_cast<uint64>(waiting_.Size()), missingRows_, rows_.FreeCount(),
                   rows_.Capacity(), maxRows_);
    }

    if (isShort || missingRows_ == 0) {
        reportedMissingRows_ = missingRows_;
    }

    if (groupTablesFull_ && !groupTablesReported_) {
        Log::Error(LogRenderer,
                   "The instance group tables are full: groups with custom data and spline meshes "
                   "wait, and custom primitive data reads zeros, until others are removed");
    }

    groupTablesReported_ = groupTablesFull_;
}

Result<void> GpuScene::Update(const RenderScene& scene, const RenderMeshTable& meshes, uint64 frame,
                              const PolyteSectionTable* sections) noexcept {
    ROCKS_TRACE_CPU_SCOPE("Renderer.GpuScene");
    if (frame <= lastFrame_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 재동기화(직전 Update 실패, 또는 직전 업로드 구간을 올리지 않음 — 그 프레임의 제거·변경
    // 목록이나 올릴 자료를 잃었다)는 전체 행을 본다.
    if (!uploaded_) {
        resync_ = true;
    }

    AdoptBufferRows();
    // 직전 업로드 자료는 다 썼다. 비워 두어야 크기를 바꿀 때 복사하지 않는다.
    ranges_.Clear();
    data_.Clear();
    ListWaitingExternals();
    // 용량을 먼저 모두 확보한다(실패하면 매핑을 바꾸지 않고 다음 Update가 재동기화한다).
    Result<void> reserved = CollectTouched(scene);
    if (reserved) {
        reserved = Reserve(scene, BoundsOf(scene));
    }

    if (!reserved) {
        resync_ = true;
        return reserved;
    }

    const usize oldRows = gpuRowOf_.Size();
    (void)gpuRowOf_.TryResize(scene.RowCount());
    for (usize row = oldRows; row < gpuRowOf_.Size(); ++row) {
        gpuRowOf_[row] = NoGpuSceneRow;
    }

    (void)primitiveData_.TryResize(scene.RowCount());
    rows_.ReturnReleased(frame);
    groups_.Begin(scene.RowCount(), frame);
    uploadSpans_.Clear();
    waiting_.Clear();
    missingRows_ = 0;
    oversizedRows_ = 0;
    groupTablesFull_ = false;
    lastFrame_ = frame;
    // 놓은 바깥 행을 격리한다(해제 표시를 올린다 — 장면 행 제거와 같다).
    for (const uint32 gpuRow : externalReleases_) {
        if (const uint32 index = ExternalIndexOf(gpuRow); index != NoGpuSceneRow) {
            // 새 주인이 있는 번호의 값 자리는 그 행이 이어 쓴다.
            if (!externals_[index].live) {
                groups_.RemovePrimitiveData(externals_[index].primitiveDataElements, frame);
            }

            Quarantine(ElementRange{gpuRow, 1}, frame);
        }
    }

    externalReleases_.Clear();
    if (resync_) {
        ResyncRows(scene, frame);
    } else {
        // 제거 행의 GPU 행을 먼저 격리한다(같은 프레임 제거 → 재추가는 다른 행을 받는다).
        for (const uint32 row : scene.RemovedRows()) {
            ReleaseSceneRow(row, frame);
        }

        // 잡거나 바꾼 바깥 행이다(그 뒤 놓은 행은 위에서 격리했다).
        for (const uint32 gpuRow : externalDirty_) {
            if (const uint32 index = ExternalIndexOf(gpuRow); IsLiveExternal(gpuRow, index)) {
                PlaceExternalRow(externals_[index], frame);
            }
        }
    }

    externalDirty_.Clear();
    for (const TouchedRow& touched : touched_) {
        if (scene.InstanceGroup(touched.sceneRow) != nullptr) {
            PlaceGroup(scene, touched.sceneRow, frame);
        } else {
            PlaceInstance(scene, touched.sceneRow, touched.isDirty, frame);
        }
    }

    groups_.Finish();
    PlanGrowth();
    ReportShortage();
    resync_ = false;
    uploaded_ = false;
    BuildUpload(scene, meshes, sections);
    return Result<void>::Success();
}

void GpuScene::PackRows(const RenderScene& scene, const RenderMeshTable& meshes,
                        const PolyteSectionTable* sections, uint32 firstRow, uint32 count,
                        shader::ShaderFloat4* out) const noexcept {
    // 묶음의 행은 이어져 있다. 같은 묶음이면 앞에서 만든 값을 다시 쓴다.
    uint32 groupRow = NoGpuSceneRow;
    GroupEntryContext context;
    for (uint32 gpuRow = firstRow; gpuRow < firstRow + count;
         ++gpuRow, out += GpuSceneInstanceFloat4Count) {
        const uint32 sceneRow = sceneRowOf_[gpuRow];
        if (sceneRow == NoGpuSceneRow) {
            PackFreeEntry(out);
            continue;
        }

        if (const uint32 external = ExternalIndexOf(gpuRow); external != NoGpuSceneRow) {
            PackExternalGpuSceneEntry(externals_[external].entry,
                                      externals_[external].primitiveDataElements, out);
            continue;
        }

        if (gpuRowOf_[sceneRow] == gpuRow) {
            PackGpuSceneEntry(scene, sceneRow, meshes, out, sections,
                              groups_.SplineElementOf(sceneRow), primitiveData_[sceneRow]);
            continue;
        }

        if (gpuRow == LightmapRowOf(sceneRow)) {
            if (scene.HasLightmap(sceneRow)) {
                PackGpuSceneLightmapRow(scene.StaticLighting(sceneRow),
                                        scene.LightmapAtlasOf(sceneRow), out);
            } else {
                PackGpuSceneUnbuiltLightmapRow(scene.UnbuiltLightmap(sceneRow), out);
            }

            continue;
        }

        if (groupRow != sceneRow) {
            groupRow = sceneRow;
            context = MakeGroupContext(scene, sceneRow, *groups_.Find(sceneRow), meshes, sections,
                                       primitiveData_[sceneRow]);
        }

        // 구간의 남는 끝과 빈 자리는 해제한 행과 같다.
        const uint32 slot = gpuRow - context.firstRow;
        if (context.group->IsOccupied(slot)) {
            PackGroupEntry(context, slot, out);
        } else {
            PackFreeEntry(out);
        }
    }
}

void GpuScene::BuildUpload(const RenderScene& scene, const RenderMeshTable& meshes,
                           const PolyteSectionTable* sections) noexcept {
    MergeElementRanges(uploadSpans_);
    ranges_.Clear();
    usize rows = 0;
    for (const ElementRange& span : uploadSpans_) {
        // 용량은 Reserve가 확보했다.
        (void)ranges_.TryPushBack(
            GpuSceneUploadRange{span.first, span.count, rows * GpuSceneInstanceFloat4Count});
        rows += span.count;
    }

    data_.Clear();
    (void)data_.TryResize(rows * GpuSceneInstanceFloat4Count);
    for (const GpuSceneUploadRange& range : ranges_) {
        const auto pack = [&](usize begin, usize end) noexcept {
            PackRows(scene, meshes, sections, range.firstRow + static_cast<uint32>(begin),
                     static_cast<uint32>(end - begin),
                     data_.Data() + range.firstFloat4 + begin * GpuSceneInstanceFloat4Count);
        };
        if (scheduler_ != nullptr && range.rowCount > PackBatchRows) {
            ParallelForOptions options;
            options.minBatchSize = PackBatchRows;
            // 본문은 실패하지 않고, helper를 못 얻으면 호출 스레드가 모두 한다.
            (void)ParallelFor(*scheduler_, *allocator_, range.rowCount, pack, options);
        } else {
            pack(0, range.rowCount);
        }
    }
}

Result<void> UploadGpuScene(graphics::Device& device, graphics::BufferHandle buffer,
                            GpuScene& scene) noexcept {
    constexpr uint64 EntryBytes = GpuSceneInstanceFloat4Count * sizeof(shader::ShaderFloat4);
    const Span<const shader::ShaderFloat4> data = scene.UploadData();
    for (const GpuSceneUploadRange& range : scene.UploadRanges()) {
        const auto* bytes = reinterpret_cast<const uint8*>(data.Data() + range.firstFloat4);
        if (auto updated =
                device.UpdateBuffer(buffer, range.firstRow * EntryBytes,
                                    Span<const uint8>(bytes, range.rowCount * EntryBytes));
            !updated) {
            return updated;
        }
    }

    scene.MarkUploaded();
    return Result<void>::Success();
}

} // namespace rocks::render
