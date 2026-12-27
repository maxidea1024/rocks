#include <Renderer/GpuScene.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <Platform/Fatal.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/PolyteSectionTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>
#include <Shared/GpuSceneLayout.h>

namespace rocks::render {

namespace {

// 행렬 열 셋(local → world 3×4)이다.
constexpr int GpuSceneMatrixColumns = 3;

void PushReservedGpuRow(Array<uint32>& values, uint32 value) noexcept {
    // 용량을 먼저 확보한 배열만 부른다.
    (void)values.TryPushBack(value);
}

// 위치 상위(double-float high)다: float(원점).
Vec3d HighPart(const Vec3d& origin) noexcept {
    return Vec3d(static_cast<double>(static_cast<float>(origin.x)),
                 static_cast<double>(static_cast<float>(origin.y)),
                 static_cast<double>(static_cast<float>(origin.z)));
}

// 위치 상위 xyz와 w다.
shader::ShaderFloat4 PositionFloat4(const Vec3d& high, float w) noexcept {
    return {static_cast<float>(high.x), static_cast<float>(high.y), static_cast<float>(high.z), w};
}

shader::ShaderFloat4 LightmapRowFloat4(const Vec4& value) noexcept {
    return {value.x, value.y, value.z, value.w};
}

// 라이트맵이 없는 물체의 float4 9 w다(GpuSceneLayout.h — 음수: 채널, 굽기 전 해상도, texel 상태).
// 받을 수 없으면 0이다.
float PackUnbuiltLightmap(const RenderUnbuiltLightmapDesc& lightmap) noexcept {
    static_assert((RenderUnbuiltLightmapMaxResolution + 1) * GpuSceneUnbuiltLightmapScale <=
                          GpuSceneUnbuiltLightmapMarkScale &&
                      RenderLightmapTexelMarkCount * GpuSceneUnbuiltLightmapMarkScale < (1u << 24),
                  "the packed value must be exact in a float");
    return lightmap.innerResolution == 0
               ? 0.0f
               : -static_cast<float>(lightmap.texCoordIndex +
                                     lightmap.innerResolution * GpuSceneUnbuiltLightmapScale +
                                     static_cast<uint32>(lightmap.mark) *
                                         GpuSceneUnbuiltLightmapMarkScale);
}

// 상위 기준 상대 local → world 행렬의 열 셋이다(dot(float4(p, 1), 열 j) = world j − 상위 j).
void MatrixColumns(const Mat4d& localToWorld, const Vec3d& high,
                   shader::ShaderFloat4* out) noexcept {
    const double highComponent[GpuSceneMatrixColumns] = {high.x, high.y, high.z};
    for (int column = 0; column < GpuSceneMatrixColumns; ++column) {
        out[column] = {static_cast<float>(localToWorld.At(0, column)),
                       static_cast<float>(localToWorld.At(1, column)),
                       static_cast<float>(localToWorld.At(2, column)),
                       static_cast<float>(localToWorld.At(3, column) - highComponent[column])};
    }
}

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
                               shader::ShaderFloat4* out) noexcept {
    const Vec3d high = HighPart(entry.localToWorld.GetTranslation());
    const uint32 flags =
        (entry.localToWorld.Determinant() < 0.0 ? GpuSceneInstanceFlagNegativeDeterminant : 0u) |
        (entry.singleSampleStationaryShadow ? GpuSceneInstanceFlagSingleSampleShadow : 0u) |
        EditorGpuSceneFlags(entry.editorFlags);
    out[GpuSceneCurrentPositionFloat4] = PositionFloat4(high, static_cast<float>(flags));
    MatrixColumns(entry.localToWorld, high, out + GpuSceneCurrentMatrixFloat4);
    out[GpuScenePreviousPositionFloat4] =
        PositionFloat4(high, static_cast<float>(entry.localBounds.sphereRadius));
    MatrixColumns(entry.localToWorld, high, out + GpuScenePreviousMatrixFloat4);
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
    // 바깥 행은 WPO를 늘 평가하고 자르지 않는다(53.5절).
    out[GpuSceneWorldOffsetFloat4] = {};
}

} // namespace

uint32 PolyteRowOf(const RenderScene& scene, uint32 sceneRow,
                   const RenderMeshTable& meshes) noexcept {
    if (scene.Kind(sceneRow) != RenderInstanceKind::StaticMesh ||
        (scene.Flags(sceneRow) & RenderInstanceNoPolyte) != 0 ||
        scene.PolyteMaterialsOf(sceneRow) == PolyteMaterials::Unsupported) {
        return NoPolyteMesh;
    }

    const RenderMesh* mesh = meshes.Find(scene.Mesh(sceneRow));
    return mesh != nullptr ? mesh->polyteRow : NoPolyteMesh;
}

void PackGpuSceneEntry(const RenderScene& scene, uint32 sceneRow, const RenderMeshTable& meshes,
                       shader::ShaderFloat4* out, const PolyteSectionTable* sections) noexcept {
    const Mat4d& current = scene.LocalToWorld(sceneRow);
    const Mat4d& previous = scene.PreviousLocalToWorld(sceneRow);
    const Vec3d currentHigh = HighPart(current.GetTranslation());
    const Vec3d previousHigh = HighPart(previous.GetTranslation());
    if (scene.Kind(sceneRow) != RenderInstanceKind::Particles &&
        meshes.Find(scene.Mesh(sceneRow)) == nullptr) {
        platform::Fatal("GPU Scene entry for a live instance whose mesh is not live");
    }

    const RenderLocalBounds& bounds = scene.LocalBounds(sceneRow);
    const uint32 sceneFlags = scene.Flags(sceneRow);

    // 표시 비트는 정수값 float다(21.7절 — denormal 손실 방지).
    const uint32 flags =
        (scene.NegativeDeterminant(sceneRow) ? GpuSceneInstanceFlagNegativeDeterminant : 0u) |
        EditorGpuSceneFlags(sceneFlags) |
        ((sceneFlags & RenderInstanceSingleSampleStationaryShadow) != 0
             ? GpuSceneInstanceFlagSingleSampleShadow
             : 0u) |
        (scene.EvaluatesWorldOffset(sceneRow) ? 0u : GpuSceneInstanceFlagWorldOffsetOff) |
        (scene.PolyteMaterialsOf(sceneRow) == PolyteMaterials::Masked &&
                 (sceneFlags & RenderInstancePolyteForceMasked) == 0
             ? GpuSceneInstanceFlagPolyteMasked
             : 0u);
    out[GpuSceneCurrentPositionFloat4] = PositionFloat4(currentHigh, static_cast<float>(flags));
    MatrixColumns(current, currentHigh, out + GpuSceneCurrentMatrixFloat4);
    out[GpuScenePreviousPositionFloat4] =
        PositionFloat4(previousHigh, static_cast<float>(bounds.sphereRadius));
    MatrixColumns(previous, previousHigh, out + GpuScenePreviousMatrixFloat4);
    // per-instance random은 비 ISM이라 0이다(21.6.1절).
    out[GpuSceneBoundsCenterFloat4] = {static_cast<float>(bounds.center.x),
                                       static_cast<float>(bounds.center.y),
                                       static_cast<float>(bounds.center.z), 0.0f};
    out[GpuSceneBoundsExtentFloat4] = {
        static_cast<float>(bounds.extent.x), static_cast<float>(bounds.extent.y),
        static_cast<float>(bounds.extent.z), PackUnbuiltLightmap(scene.UnbuiltLightmap(sceneRow))};
    const Vec3d actor = scene.ActorWorldPosition(sceneRow) - currentHigh;
    // w는 편집 Wireframe 색이다(42.5c절 RN6c — 정수값 float).
    const Color wire = scene.WireframeColor(sceneRow);
    const uint32 packedWire =
        wire.r + wire.g * GpuSceneWireframeGreenScale + wire.b * GpuSceneWireframeBlueScale;
    out[GpuSceneActorFloat4] = {static_cast<float>(actor.x), static_cast<float>(actor.y),
                                static_cast<float>(actor.z), static_cast<float>(packedWire)};
    const uint32 polyteRow = PolyteRowOf(scene, sceneRow, meshes);
    const uint32 sectionStart =
        polyteRow != NoPolyteMesh && sections != nullptr ? sections->StartOf(sceneRow) : 0u;
    out[GpuSceneWorldOffsetFloat4] = {
        scene.WorldOffsetExtent(sceneRow),
        static_cast<float>(scene.WorldOffsetDisableDistanceSquared(sceneRow)),
        // 없으면(NoPolyteMesh) 더해서 0이 된다.
        static_cast<float>(polyteRow + 1u), static_cast<float>(sectionStart)};
}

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

void PackGpuSceneVolumeLightmapRow(const Box<double>& bounds, const VolumeLightmapLayout& layout,
                                   shader::ShaderFloat4* out) noexcept {
    for (uint32 float4 = 0; float4 < GpuSceneInstanceFloat4Count; ++float4) {
        out[float4] = {};
    }

    const Vec3d high = HighPart(bounds.min);
    out[GpuSceneVolumeLightmapOriginHighFloat4] =
        PositionFloat4(high, static_cast<float>(GpuSceneInstanceFlagFree));
    out[GpuSceneVolumeLightmapOriginLowFloat4] =
        PositionFloat4(bounds.min - high, static_cast<float>(layout.brickSize));
    const IntVec3& cells = layout.indirectionDimensions;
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
    : capacity_(desc.capacity), frameSlots_(desc.frameSlots), gpuRowOf_(allocator),
      lightmapRowOf_(allocator), sceneRowOf_(allocator), free_(allocator), released_(allocator),
      quarantine_(allocator), waiting_(allocator), pending_(allocator), uploadRows_(allocator),
      ranges_(allocator), data_(allocator), externals_(allocator), freeExternals_(allocator),
      externalDirty_(allocator), externalReleases_(allocator) {
    if (desc.capacity == 0 || desc.frameSlots < MinFrameSlots || desc.frameSlots > MaxFrameSlots) {
        platform::Fatal(
            "GpuSceneDesc needs a capacity and frameSlots in MinFrameSlots..MaxFrameSlots");
    }
}

void GpuScene::CompactQuarantine() noexcept {
    // 풀린 앞부분을 지운다(배열이 누적 제거 수만큼 자라지 않게 — 할당 없음).
    if (quarantineHead_ == 0) {
        return;
    }

    const usize live = quarantine_.Size() - quarantineHead_;
    for (usize index = 0; index < live; ++index) {
        quarantine_[index] = quarantine_[quarantineHead_ + index];
    }

    (void)quarantine_.TryResize(live);
    quarantineHead_ = 0;
}

void GpuScene::ReleaseQuarantine(uint64 frame) noexcept {
    // 해제 프레임 + slot 수 ≤ 이번 프레임이면 그 프레임까지의 GPU 일은 끝났다(22.7절 귀납). 풀린
    // 행을 모아 내림차순으로 정렬한 뒤 빈 행 목록(내림차순)과 한 번에 merge한다(대량 해제에도
    // 선형).
    released_.Clear();
    while (quarantineHead_ < quarantine_.Size() &&
           quarantine_[quarantineHead_].releasedFrame + frameSlots_ <= frame) {
        PushReservedGpuRow(released_, quarantine_[quarantineHead_].row);
        ++quarantineHead_;
    }

    if (released_.IsEmpty()) {
        return;
    }

    released_.Sort([](uint32 left, uint32 right) noexcept { return left > right; });
    const usize freeCount = free_.Size();
    (void)free_.TryResize(freeCount + released_.Size());
    usize from = freeCount;
    usize releasedLeft = released_.Size();
    usize to = freeCount + released_.Size();
    while (releasedLeft > 0) {
        if (from > 0 && free_[from - 1] < released_[releasedLeft - 1]) {
            free_[--to] = free_[--from];
        } else {
            free_[--to] = released_[--releasedLeft];
        }
    }
}

uint32 GpuScene::TakeFreeRow() noexcept {
    if (!free_.IsEmpty()) {
        return free_.TryPopBack().Value();
    }

    if (nextUnused_ < capacity_) {
        PushReservedGpuRow(sceneRowOf_, NoGpuSceneRow);
        return nextUnused_++;
    }

    return NoGpuSceneRow;
}

void GpuScene::Quarantine(uint32 gpuRow, uint64 frame) noexcept {
    const uint32 sceneRow = sceneRowOf_[gpuRow];
    if (sceneRow < gpuRowOf_.Size() && gpuRowOf_[sceneRow] == gpuRow) {
        gpuRowOf_[sceneRow] = NoGpuSceneRow;
    }

    if (const uint32 owner = LightmapSceneRow(sceneRow);
        owner != NoGpuSceneRow && lightmapRowOf_[owner] == gpuRow) {
        lightmapRowOf_[owner] = NoGpuSceneRow;
    }

    sceneRowOf_[gpuRow] = NoGpuSceneRow;
    (void)quarantine_.TryPushBack(QuarantinedRow{gpuRow, frame});
    PushReservedGpuRow(uploadRows_, gpuRow);
}

void GpuScene::QuarantineSceneRow(uint32 sceneRow, uint64 frame) noexcept {
    if (gpuRowOf_[sceneRow] != NoGpuSceneRow) {
        Quarantine(gpuRowOf_[sceneRow], frame);
    }

    if (lightmapRowOf_[sceneRow] != NoGpuSceneRow) {
        Quarantine(lightmapRowOf_[sceneRow], frame);
    }
}

bool GpuScene::HasFreeRows(uint32 count) const noexcept {
    return free_.Size() + (capacity_ - nextUnused_) >= count;
}

uint32 GpuScene::AssignRow(uint32 value) noexcept {
    const uint32 gpuRow = TakeFreeRow();
    if (gpuRow == NoGpuSceneRow) {
        platform::Fatal("GpuScene::AssignRow called without a free row");
    }

    sceneRowOf_[gpuRow] = value;
    if (gpuRow + 1 > highWater_) {
        highWater_ = gpuRow + 1;
    }

    PushReservedGpuRow(uploadRows_, gpuRow);
    return gpuRow;
}

uint32 GpuScene::LightmapSceneRow(uint32 value) noexcept {
    // 빈 행(모든 bit)과 바깥 행은 위 bit가 켜져 있다.
    if ((value & ExternalGpuSceneRowBit) != 0 || (value & LightmapGpuSceneRowBit) == 0) {
        return NoGpuSceneRow;
    }

    return value & ~LightmapGpuSceneRowBit;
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

    // 자리를 먼저 모두 확보한다(놓기는 할당 없이 externalReleases_에 넣는다).
    const usize slots = externals_.Size() + (freeExternals_.IsEmpty() ? 1u : 0u);
    Result<void> reserved = Result<void>::Success();
    const auto ensure = [&reserved](auto& values, usize capacity) noexcept {
        if (reserved) {
            reserved = values.TryEnsureCapacity(capacity);
        }
    };
    ensure(externals_, slots);
    ensure(sceneRowOf_, nextUnused_ + usize{1});
    ensure(externalDirty_, externalDirty_.Size() + 1);
    ensure(externalReleases_, externalReleases_.Size() + externalLive_ + usize{1});
    ensure(freeExternals_, slots);
    if (!reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    const uint32 gpuRow = TakeFreeRow();
    if (gpuRow == NoGpuSceneRow) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    uint32 index = 0;
    if (!freeExternals_.IsEmpty()) {
        index = freeExternals_.TryPopBack().Value();
    } else {
        (void)externals_.TryPushBack(ExternalRow{});
        index = static_cast<uint32>(externals_.Size() - 1);
    }

    externals_[index] = ExternalRow{entry, gpuRow, true};
    sceneRowOf_[gpuRow] = ExternalGpuSceneRowBit | index;
    if (gpuRow + 1 > highWater_) {
        highWater_ = gpuRow + 1;
    }

    ++externalLive_;
    PushReservedGpuRow(externalDirty_, gpuRow);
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

    externals_[index].entry = entry;
    PushReservedGpuRow(externalDirty_, row);
    return Result<void>::Success();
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
    PushReservedGpuRow(externalReleases_, row);
    (void)freeExternals_.TryPushBack(index);
}

Result<void> GpuScene::Update(const RenderScene& scene, const RenderMeshTable& meshes, uint64 frame,
                              const PolyteSectionTable* sections) noexcept {
    if (frame <= lastFrame_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const uint32> removed = scene.RemovedRows();
    const Span<const uint32> dirty = scene.DirtyRows();
    const usize rows = scene.RowCount();
    // 재동기화(직전 Update 실패, 또는 직전 업로드 구간을 올리지 않음 — 그 프레임의 제거·변경
    // 목록이나 올릴 자료를 잃었다)는 전체 행을 본다.
    if (!uploaded_) {
        resync_ = true;
    }

    // 놓은 바깥 행은 이번에 격리하고, 바꾼 바깥 행은 이번에 올린다(재동기화는 모든 GPU 행을 본다).
    const usize externalReleases = externalReleases_.Size();
    // 라이트맵을 가진 장면 행은 GPU 행이 둘이다.
    constexpr usize RowsPerInstance = 2;
    const usize releaseBound =
        resync_ ? nextUnused_ : removed.Size() * RowsPerInstance + externalReleases;
    const usize candidates = resync_ ? rows : waiting_.Size() + dirty.Size();
    const usize assignBound = candidates * RowsPerInstance;
    const usize uploadBound =
        releaseBound + assignBound + (resync_ ? nextUnused_ : dirty.Size() + externalDirty_.Size());
    const usize uniqueBound = uploadBound < capacity_ ? uploadBound : capacity_;
    const usize unusedRows = capacity_ - nextUnused_;
    const usize newRows = assignBound < unusedRows ? assignBound : unusedRows;

    // 용량을 먼저 모두 확보한다(실패하면 매핑을 바꾸지 않고 다음 Update가 재동기화한다).
    CompactQuarantine();
    Result<void> reserved = Result<void>::Success();
    const auto ensure = [&reserved](auto& values, usize capacity) noexcept {
        if (reserved) {
            reserved = values.TryEnsureCapacity(capacity);
        }
    };
    ensure(gpuRowOf_, rows);
    ensure(lightmapRowOf_, rows);
    ensure(sceneRowOf_, nextUnused_ + newRows);
    ensure(free_, free_.Size() + quarantine_.Size());
    ensure(released_, quarantine_.Size());
    ensure(quarantine_, quarantine_.Size() + releaseBound);
    ensure(uploadRows_, uploadBound);
    ensure(waiting_, candidates);
    ensure(pending_, candidates);
    ensure(data_, uniqueBound * GpuSceneInstanceFloat4Count);
    ensure(ranges_, uniqueBound);
    if (!reserved) {
        resync_ = true;
        return reserved;
    }

    const usize oldRows = gpuRowOf_.Size();
    (void)gpuRowOf_.TryResize(rows);
    (void)lightmapRowOf_.TryResize(rows);
    for (usize row = oldRows; row < rows; ++row) {
        gpuRowOf_[row] = NoGpuSceneRow;
        lightmapRowOf_[row] = NoGpuSceneRow;
    }

    ReleaseQuarantine(frame);
    uploadRows_.Clear();
    pending_.Clear();
    // 놓은 바깥 행을 격리한다(해제 표시를 올린다 — 장면 행 제거와 같다).
    for (const uint32 gpuRow : externalReleases_) {
        if (ExternalIndexOf(gpuRow) != NoGpuSceneRow) {
            Quarantine(gpuRow, frame);
        }
    }

    externalReleases_.Clear();
    if (resync_) {
        // 살아 있지 않거나 다른 장면 행을 가리키게 된 GPU 행을 해제하고, 남은 행은 모두 다시
        // 올린다(바깥 행은 잡힌 것만 남는다 — 놓은 것은 위에서 격리했다).
        for (uint32 gpuRow = 0; gpuRow < nextUnused_; ++gpuRow) {
            const uint32 sceneRow = sceneRowOf_[gpuRow];
            if (sceneRow == NoGpuSceneRow) {
                continue;
            }

            if (const uint32 external = ExternalIndexOf(gpuRow); external != NoGpuSceneRow) {
                if (IsLiveExternal(gpuRow, external)) {
                    PushReservedGpuRow(uploadRows_, gpuRow);
                }

                continue;
            }

            if (const uint32 owner = LightmapSceneRow(sceneRow); owner != NoGpuSceneRow) {
                if (scene.IsRowAlive(owner) && scene.HasLightmap(owner) &&
                    lightmapRowOf_[owner] == gpuRow) {
                    PushReservedGpuRow(uploadRows_, gpuRow);
                } else {
                    Quarantine(gpuRow, frame);
                }

                continue;
            }

            // 잃은 프레임에 라이트맵이 생긴 행은 두 행을 함께 다시 받는다(아래 배정 후보).
            const bool missingLightmap = scene.IsRowAlive(sceneRow) &&
                                         scene.HasLightmap(sceneRow) &&
                                         lightmapRowOf_[sceneRow] == NoGpuSceneRow;
            if (!scene.IsRowAlive(sceneRow) || gpuRowOf_[sceneRow] != gpuRow || missingLightmap) {
                Quarantine(gpuRow, frame);
            } else {
                PushReservedGpuRow(uploadRows_, gpuRow);
            }
        }

        for (uint32 row = 0; row < rows; ++row) {
            if (scene.IsRowAlive(row) && gpuRowOf_[row] == NoGpuSceneRow) {
                PushReservedGpuRow(pending_, row);
            }
        }
    } else {
        // 제거 행의 GPU 행을 먼저 격리한다(같은 프레임 제거 → 재추가는 다른 행을 받는다).
        for (const uint32 row : removed) {
            QuarantineSceneRow(row, frame);
        }

        // 배정 후보: 대기 행과 이번 변경 행 가운데 GPU 행이 없는 살아 있는 행(장면 행 순, 중복
        // 없음).
        usize waitAt = 0;
        usize dirtyAt = 0;
        while (waitAt < waiting_.Size() || dirtyAt < dirty.Size()) {
            uint32 row = 0;
            if (dirtyAt == dirty.Size() ||
                (waitAt < waiting_.Size() && waiting_[waitAt] <= dirty[dirtyAt])) {
                row = waiting_[waitAt++];
                if (dirtyAt < dirty.Size() && dirty[dirtyAt] == row) {
                    ++dirtyAt;
                }
            } else {
                row = dirty[dirtyAt++];
            }

            if (scene.IsRowAlive(row) && gpuRowOf_[row] == NoGpuSceneRow) {
                PushReservedGpuRow(pending_, row);
            }
        }

        // 이미 GPU 행이 있는 변경 행을 다시 올린다(이번에 배정되는 행은 아래에서 넣는다 — 정렬 뒤
        // 중복 제거).
        for (const uint32 row : dirty) {
            if (gpuRowOf_[row] != NoGpuSceneRow) {
                PushReservedGpuRow(uploadRows_, gpuRowOf_[row]);
            }
        }

        // 잡거나 바꾼 바깥 행이다(그 뒤 놓은 행은 위에서 격리했다).
        for (const uint32 gpuRow : externalDirty_) {
            if (IsLiveExternal(gpuRow, ExternalIndexOf(gpuRow))) {
                PushReservedGpuRow(uploadRows_, gpuRow);
            }
        }
    }

    externalDirty_.Clear();
    waiting_.Clear();
    for (const uint32 row : pending_) {
        const bool lightmap = scene.HasLightmap(row);
        if (!HasFreeRows(lightmap ? RowsPerInstance : 1)) {
            // 용량을 넘었다: 장면에 남되 그리지 않고 다음 프레임에 다시 본다.
            PushReservedGpuRow(waiting_, row);
            continue;
        }

        gpuRowOf_[row] = AssignRow(row);
        if (lightmap) {
            lightmapRowOf_[row] = AssignRow(LightmapGpuSceneRowBit | row);
        }
    }

    if (!waiting_.IsEmpty()) {
        Log::Error(LogRenderer,
                   "GPU Scene is full: {Waiting} instances wait for a row (capacity {Capacity})",
                   static_cast<uint64>(waiting_.Size()), capacity_);
    }

    resync_ = false;
    uploaded_ = false;
    lastFrame_ = frame;
    BuildUpload(scene, meshes, sections);
    return Result<void>::Success();
}

void GpuScene::BuildUpload(const RenderScene& scene, const RenderMeshTable& meshes,
                           const PolyteSectionTable* sections) noexcept {
    uploadRows_.Sort();
    usize unique = 0;
    for (usize index = 0; index < uploadRows_.Size(); ++index) {
        if (unique == 0 || uploadRows_[unique - 1] != uploadRows_[index]) {
            uploadRows_[unique++] = uploadRows_[index];
        }
    }

    // 용량은 Update가 확보했다(unique ≤ uniqueBound).
    (void)uploadRows_.TryResize(unique);
    ranges_.Clear();
    data_.Clear();
    (void)data_.TryResize(unique * GpuSceneInstanceFloat4Count);
    for (usize index = 0; index < unique; ++index) {
        const uint32 gpuRow = uploadRows_[index];
        shader::ShaderFloat4* entry = data_.Data() + index * GpuSceneInstanceFloat4Count;
        const uint32 sceneRow = sceneRowOf_[gpuRow];
        if (sceneRow == NoGpuSceneRow) {
            // 해제 행: 빈 항목에 해제 표시(UE도 해제 행을 무효 값으로 지운다).
            for (uint32 float4 = 0; float4 < GpuSceneInstanceFloat4Count; ++float4) {
                entry[float4] = {};
            }

            entry[GpuSceneCurrentPositionFloat4].w = static_cast<float>(GpuSceneInstanceFlagFree);
        } else if (const uint32 external = ExternalIndexOf(gpuRow); external != NoGpuSceneRow) {
            PackExternalGpuSceneEntry(externals_[external].entry, entry);
        } else if (const uint32 owner = LightmapSceneRow(sceneRow); owner != NoGpuSceneRow) {
            PackGpuSceneLightmapRow(scene.StaticLighting(owner), scene.LightmapAtlasOf(owner),
                                    entry);
        } else {
            PackGpuSceneEntry(scene, sceneRow, meshes, entry, sections);
            if (lightmapRowOf_[sceneRow] != NoGpuSceneRow) {
                entry[GpuSceneBoundsExtentFloat4].w =
                    static_cast<float>(lightmapRowOf_[sceneRow] + 1);
            }
        }

        if (!ranges_.IsEmpty() && ranges_.Last().firstRow + ranges_.Last().rowCount == gpuRow) {
            ++ranges_.Last().rowCount;
            continue;
        }

        (void)ranges_.TryPushBack(
            GpuSceneUploadRange{gpuRow, 1, index * GpuSceneInstanceFloat4Count});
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
