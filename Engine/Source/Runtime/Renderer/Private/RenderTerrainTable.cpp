#include <Renderer/RenderTerrainTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace {

// subsection 칸 수 하한·상한이다(UE 지형 subsection 크기 7·15·31·63·127·255).
constexpr uint32 TerrainMinSubsectionSizeQuads = 7;
constexpr uint32 TerrainMaxSubsectionSizeQuads = 255;
// subsection 수 상한(한 변)이다(UE NumSubsections 1 또는 2).
constexpr uint32 TerrainMaxSubsections = 2;

bool IsFiniteVec4(const Vec4& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z) &&
           math::IsFinite(value.w);
}

// UE 지형 component의 최대 LOD(CeilLogTwo(SubsectionSizeQuads + 1) − 1 —
// LandscapeRender.cpp:1393)다.
int32 TerrainMaxLod(uint32 subsectionSizeQuads) noexcept {
    int32 lod = 0;
    while ((1u << (lod + 1)) < subsectionSizeQuads + 1) {
        ++lod;
    }

    return lod;
}

// 바깥 GPU 행 값이다(지형은 정적이라 이전 변환은 현재와 같다).
GpuSceneExternalEntry TerrainGpuEntry(const TerrainRenderDesc& desc) noexcept {
    GpuSceneExternalEntry entry;
    entry.localToWorld = desc.localToWorld;
    entry.actorWorldPosition = desc.actorWorldPosition;
    entry.localBounds = desc.localBounds;
    return entry;
}

} // namespace

RenderTerrainTable::RenderTerrainTable(Allocator& allocator) noexcept
    : allocator_(&allocator), rows_(allocator) {
}

const char* RenderTerrainTable::ValidateDesc(const TerrainRenderDesc& desc) noexcept {
    const RenderLocalBounds& local = desc.localBounds;
    const BoxSphereBounds<double>& world = desc.bounds;
    if (!desc.localToWorld.IsFinite() || !desc.actorWorldPosition.IsFinite() ||
        !local.center.IsFinite() || !local.extent.IsFinite() ||
        !math::IsFinite(local.sphereRadius) || !world.origin.IsFinite() ||
        !world.boxExtent.IsFinite() || !math::IsFinite(world.sphereRadius) ||
        !IsFiniteVec4(desc.heightmapScaleBias) || !IsFiniteVec4(desc.weightmapScaleBias) ||
        !math::IsFinite(desc.weightmapSubsectionOffset.x) ||
        !math::IsFinite(desc.weightmapSubsectionOffset.y) ||
        !math::IsFinite(desc.lod0ScreenSizeSquared) ||
        !math::IsFinite(desc.lod1ScreenSizeSquared) ||
        !math::IsFinite(desc.lodOnePlusDistributionScalarSquared) ||
        !math::IsFinite(desc.lastLodScreenSizeSquared) || !math::IsFinite(desc.lodBlendRange) ||
        !math::IsFinite(desc.maxDrawDistance)) {
        return "terrain values are not finite";
    }

    for (const float delta : desc.mipToMipMaxDeltas) {
        if (!math::IsFinite(delta)) {
            return "terrain mip-to-mip height deltas are not finite";
        }
    }

    if (local.extent.x < 0.0 || local.extent.y < 0.0 || local.extent.z < 0.0 ||
        local.sphereRadius < 0.0 || world.boxExtent.x < 0.0 || world.boxExtent.y < 0.0 ||
        world.boxExtent.z < 0.0 || world.sphereRadius < 0.0) {
        return "terrain bounds have a negative size";
    }

    const uint32 subsection = desc.subsectionSizeQuads;
    const bool powerOfTwoVerts = subsection != 0 && ((subsection + 1) & subsection) == 0;
    if (!powerOfTwoVerts || subsection < TerrainMinSubsectionSizeQuads ||
        subsection > TerrainMaxSubsectionSizeQuads || desc.numSubsections == 0 ||
        desc.numSubsections > TerrainMaxSubsections ||
        desc.componentSizeQuads != subsection * desc.numSubsections) {
        return "terrain subsection layout is not a supported size";
    }

    if (desc.heightmap.IsNull()) {
        return "terrain heightmap texture is null";
    }

    if (desc.lastLodIndex < 0 || desc.lastLodIndex > TerrainMaxLod(subsection) ||
        desc.forcedLod < NoTerrainForcedLod || desc.forcedLod > desc.lastLodIndex ||
        desc.lodBias < 0) {
        return "terrain LOD index, forced LOD or LOD bias is out of range";
    }

    if (desc.lod0ScreenSizeSquared < 0.0f || desc.lod1ScreenSizeSquared < 0.0f ||
        desc.lastLodScreenSizeSquared < 0.0f || desc.lodOnePlusDistributionScalarSquared <= 0.0f ||
        desc.lodBlendRange <= 0.0f || desc.maxDrawDistance < 0.0) {
        return "terrain LOD screen sizes, blend range or draw distance are out of range";
    }

    if (desc.materials.IsEmpty() ||
        desc.lodToMaterial.Size() != static_cast<usize>(desc.lastLodIndex) + 1) {
        return "terrain needs materials and one LOD material index per LOD";
    }

    for (const uint8 index : desc.lodToMaterial) {
        if (index >= desc.materials.Size()) {
            return "terrain LOD material index is outside the material list";
        }
    }

    return nullptr;
}

Result<void> RenderTerrainTable::Reserve(const SceneChangeList& changes) noexcept {
    usize rows = rows_.Size();
    for (const RenderTerrainAdd& add : changes.terrainAdds) {
        const uint32 index = add.id.slot.index;
        if (!add.id.IsNull() && index < RenderIdIndexLimit && index + usize{1} > rows) {
            rows = index + usize{1};
        }
    }

    if (rows == rows_.Size()) {
        return Result<void>::Success();
    }

    if (auto reserved = rows_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    while (rows_.Size() < rows) {
        (void)rows_.TryPushBack(Row(*allocator_));
    }

    return Result<void>::Success();
}

bool RenderTerrainTable::IsLive(RenderTerrainId id) const noexcept {
    return !id.IsNull() && id.slot.index < rows_.Size() && rows_[id.slot.index].alive &&
           rows_[id.slot.index].generation == id.slot.generation;
}

const TerrainRenderDesc* RenderTerrainTable::Find(RenderTerrainId id) const noexcept {
    return IsLive(id) ? &rows_[id.slot.index].desc : nullptr;
}

void RenderTerrainTable::Violation(const char* command, RenderTerrainId id,
                                   const char* reason) noexcept {
    ++contractViolations_;
    Log::Error(LogRenderer,
               "Render terrain {Command} ignored for terrain {Index}:{Generation}: {Reason}",
               command, id.slot.index, id.slot.generation, reason);
}

bool RenderTerrainTable::MaterialsLive(const TerrainRenderDesc& desc,
                                       const RenderMaterialTable& materials) noexcept {
    for (const RenderMaterialId material : desc.materials) {
        if (!material.IsNull() && !materials.Contains(material)) {
            return false;
        }
    }

    return desc.holeMaterial.IsNull() || materials.Contains(desc.holeMaterial);
}

void RenderTerrainTable::AddUsers(const TerrainRenderDesc& desc,
                                  RenderMaterialTable& materials) noexcept {
    for (const RenderMaterialId material : desc.materials) {
        if (!material.IsNull()) {
            materials.AddUser(material);
        }
    }

    if (!desc.holeMaterial.IsNull()) {
        materials.AddUser(desc.holeMaterial);
    }
}

void RenderTerrainTable::RemoveUsers(const TerrainRenderDesc& desc,
                                     RenderMaterialTable& materials) noexcept {
    for (const RenderMaterialId material : desc.materials) {
        if (!material.IsNull()) {
            materials.RemoveUser(material);
        }
    }

    if (!desc.holeMaterial.IsNull()) {
        materials.RemoveUser(desc.holeMaterial);
    }
}

Result<void> RenderTerrainTable::CopyDesc(Row& row, const TerrainRenderDesc& desc) noexcept {
    // 사본 셋의 용량을 먼저 모두 확보한다(실패하면 행은 그대로다).
    if (auto reserved = row.materials.TryEnsureCapacity(desc.materials.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = row.lodToMaterial.TryEnsureCapacity(desc.lodToMaterial.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = row.mipToMipMaxDeltas.TryEnsureCapacity(desc.mipToMipMaxDeltas.Size());
        !reserved) {
        return reserved;
    }

    row.materials.Clear();
    row.lodToMaterial.Clear();
    row.mipToMipMaxDeltas.Clear();
    (void)row.materials.TryAppend(desc.materials);
    (void)row.lodToMaterial.TryAppend(desc.lodToMaterial);
    (void)row.mipToMipMaxDeltas.TryAppend(desc.mipToMipMaxDeltas);
    row.desc = desc;
    row.desc.materials = row.materials.View();
    row.desc.lodToMaterial = row.lodToMaterial.View();
    row.desc.mipToMipMaxDeltas = row.mipToMipMaxDeltas.View();
    return Result<void>::Success();
}

void RenderTerrainTable::SyncGpuRow(Row& row, GpuScene& gpuScene) noexcept {
    const GpuSceneExternalEntry entry = TerrainGpuEntry(row.desc);
    if (row.gpuRow != NoTerrainGpuRow) {
        auto updated = gpuScene.UpdateExternalRow(row.gpuRow, entry);
        if (!updated && !row.gpuDirty) {
            // 값은 검사를 거쳤으므로 할당 실패뿐이다 — 다음 Apply가 다시 올린다.
            Log::Error(LogRenderer, "Render terrain GPU Scene row {Row} was not updated: {Error}",
                       row.gpuRow, ErrorCodeName(updated.Error()));
        }

        row.gpuDirty = !updated;

        return;
    }

    auto acquired = gpuScene.AcquireExternalRow(entry);
    row.gpuRow = acquired ? acquired.Value() : NoTerrainGpuRow;
}

void RenderTerrainTable::Apply(const SceneChangeList& changes, RenderMaterialTable& materials,
                               GpuScene& gpuScene) noexcept {
    for (const RenderTerrainId id : changes.terrainRemoves) {
        if (!IsLive(id)) {
            Violation("remove", id, "terrain id is not live");
            continue;
        }

        Row& row = rows_[id.slot.index];
        RemoveUsers(row.desc, materials);
        if (row.gpuRow != NoTerrainGpuRow) {
            gpuScene.ReleaseExternalRow(row.gpuRow);
            row.gpuRow = NoTerrainGpuRow;
        }

        row.alive = false;
        --liveCount_;
    }

    for (const RenderTerrainAdd& add : changes.terrainAdds) {
        const uint32 index = add.id.slot.index;
        if (add.id.IsNull() || index >= rows_.Size()) {
            Violation("add", add.id, "null terrain id or index exceeds RenderIdIndexLimit");
            continue;
        }

        Row& row = rows_[index];
        if (row.alive) {
            Violation("add", add.id, "terrain index is already live");
            continue;
        }

        if (add.id.slot.generation <= row.generation) {
            Violation("add", add.id, "generation is not newer than the removed terrain");
            continue;
        }

        if (const char* reason = ValidateDesc(add.desc)) {
            Violation("add", add.id, reason);
            continue;
        }

        if (!MaterialsLive(add.desc, materials)) {
            Violation("add", add.id, "a terrain material id is not live");
            continue;
        }

        if (auto copied = CopyDesc(row, add.desc); !copied) {
            Log::Error(LogRenderer,
                       "Render terrain add dropped for terrain {Index}:{Generation}: {Error}",
                       index, add.id.slot.generation, ErrorCodeName(copied.Error()));
            continue;
        }

        row.generation = add.id.slot.generation;
        row.alive = true;
        row.gpuRow = NoTerrainGpuRow;
        row.gpuDirty = false;
        AddUsers(row.desc, materials);
        ++liveCount_;
        SyncGpuRow(row, gpuScene);
    }

    for (const RenderTerrainUpdate& update : changes.terrainUpdates) {
        if (!IsLive(update.id)) {
            Violation("update", update.id, "terrain id is not live");
            continue;
        }

        if (const char* reason = ValidateDesc(update.desc)) {
            Violation("update", update.id, reason);
            continue;
        }

        if (!MaterialsLive(update.desc, materials)) {
            Violation("update", update.id, "a terrain material id is not live");
            continue;
        }

        // 옛 머티리얼을 남겨 두고 값을 바꾼 뒤, 새 사용자를 먼저 잡고 옛 사용자를 놓는다(같은
        // 머티리얼이 사용자 0을 지나지 않는다).
        Row& row = rows_[update.id.slot.index];
        TerrainRenderDesc released;
        released.holeMaterial = row.desc.holeMaterial;
        Array<RenderMaterialId> oldMaterials(*allocator_);
        Result<void> copied = oldMaterials.TryAppend(row.materials.View());
        if (copied) {
            copied = CopyDesc(row, update.desc);
        }

        if (!copied) {
            Log::Error(LogRenderer,
                       "Render terrain update dropped for terrain {Index}:{Generation}: {Error}",
                       update.id.slot.index, update.id.slot.generation,
                       ErrorCodeName(copied.Error()));
            continue;
        }

        AddUsers(row.desc, materials);
        released.materials = oldMaterials.View();
        RemoveUsers(released, materials);
        SyncGpuRow(row, gpuScene);
    }

    // GPU 행이 모자라 기다리던 component를 다시 잡는다(지형 component 수는 작다 — 전체를 본다).
    waitingCount_ = 0;
    for (Row& row : rows_) {
        if (row.alive && (row.gpuRow == NoTerrainGpuRow || row.gpuDirty)) {
            SyncGpuRow(row, gpuScene);
            waitingCount_ += row.gpuRow == NoTerrainGpuRow ? 1u : 0u;
        }
    }

    if (waitingCount_ != 0) {
        Log::Error(LogRenderer,
                   "GPU Scene is full: {Waiting} terrain components wait for a row (capacity "
                   "{Capacity})",
                   waitingCount_, gpuScene.Capacity());
    }
}

void RenderTerrainTable::Clear(RenderMaterialTable& materials) noexcept {
    for (Row& row : rows_) {
        if (row.alive) {
            RemoveUsers(row.desc, materials);
            row.alive = false;
            row.gpuRow = NoTerrainGpuRow;
        }
    }

    liveCount_ = 0;
    waitingCount_ = 0;
}

} // namespace rocks::render
