#include <Renderer/RenderTerrainTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RendererLog.h>
#include <Renderer/TerrainSharedGeometry.h>
#include <Renderer/VirtualTexturePrimitives.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

namespace {

bool IsTerrainGridCoordInRange(const IntVec2& value) noexcept {
    return value.x >= -TerrainMaxGridCoord && value.x <= TerrainMaxGridCoord &&
           value.y >= -TerrainMaxGridCoord && value.y <= TerrainMaxGridCoord;
}

bool IsFiniteVec4(const Vec4& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z) &&
           math::IsFinite(value.w);
}

// 지형 행은 이전 값을 따로 두지 않는다. 늘 같은 프레임 번호를 주면 이전 값이 지금 값을 따른다.
constexpr uint64 TerrainCustomDataFrame = 0;

// 바깥 GPU 행 값이다(지형은 정적이라 이전 변환은 현재와 같다).
GpuSceneExternalEntry TerrainGpuEntry(const TerrainRenderDesc& desc) noexcept {
    GpuSceneExternalEntry entry;
    entry.localToWorld = desc.localToWorld;
    entry.actorWorldPosition = desc.actorWorldPosition;
    entry.localBounds = desc.localBounds;
    // 지형은 정적이고 라이트맵이 없어(Ignis IG10 전) CSM 밖의 정적 그림자를 받을 다른 길이 없다.
    entry.singleSampleStationaryShadow = true;
    entry.editorFlags = desc.editorFlags;
    return entry;
}

} // namespace

RenderTerrainTable::RenderTerrainTable(Allocator& allocator) noexcept
    : allocator_(&allocator), rows_(allocator), lodGroups_(allocator), lodCells_(allocator),
      lodGroupOf_(allocator), editorDisplays_(allocator) {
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

    if ((desc.editorFlags & ~RenderInstanceEditorSelectionMask) != 0) {
        return "terrain editor flags have bits that are not editor selection bits";
    }

    for (const float delta : desc.mipToMipMaxDeltas) {
        if (!math::IsFinite(delta)) {
            return "terrain mip-to-mip height deltas are not finite";
        }
    }

    for (const Vec2& block : desc.heightBlocks) {
        if (!math::IsFinite(block.x) || !math::IsFinite(block.y) || block.x > block.y) {
            return "terrain height blocks are not finite or have a minimum above the maximum";
        }
    }

    if (local.extent.x < 0.0 || local.extent.y < 0.0 || local.extent.z < 0.0 ||
        local.sphereRadius < 0.0 || world.boxExtent.x < 0.0 || world.boxExtent.y < 0.0 ||
        world.boxExtent.z < 0.0 || world.sphereRadius < 0.0) {
        return "terrain bounds have a negative size";
    }

    if (static_cast<uint32>(desc.customDepthStencilMask) >= RenderStencilMaskCount) {
        return "terrain custom depth stencil mask is out of range";
    }

    if (desc.holeChannel > 3) {
        return "terrain hole channel is not one of the four weightmap channels";
    }

    const uint32 subsection = desc.subsectionSizeQuads;
    const bool powerOfTwoVerts = subsection != 0 && ((subsection + 1) & subsection) == 0;
    if (!powerOfTwoVerts || subsection < TerrainMinSubsectionSizeQuads ||
        subsection > TerrainMaxSubsectionSizeQuads || desc.numSubsections == 0 ||
        desc.numSubsections > TerrainMaxSubsections ||
        desc.componentSizeQuads != subsection * desc.numSubsections) {
        return "terrain subsection layout is not a supported size";
    }

    if (!desc.heightBlocks.IsEmpty() &&
        desc.heightBlocks.Size() != TerrainHeightBlockCount(desc.componentSizeQuads)) {
        return "terrain height block count does not match the component size";
    }

    if (!IsTerrainGridCoordInRange(desc.gridCoord) ||
        !IsTerrainGridCoordInRange(desc.sectionBase)) {
        return "terrain grid coordinate or section base is out of range";
    }

    if (desc.heightmap.IsNull()) {
        return "terrain heightmap texture is null";
    }

    if (desc.heightmapSize.x <= 0 || desc.heightmapSize.y <= 0) {
        return "terrain heightmap size is not positive";
    }

    if (desc.lastLodIndex < 0 || desc.lastLodIndex > TerrainMaxLodIndex(subsection) ||
        desc.forcedLod < NoTerrainForcedLod ||
        (desc.forcedLod != NoTerrainForcedLod && desc.forcedLod != desc.lastLodIndex) ||
        desc.lodBias < 0) {
        return "terrain LOD index, forced LOD or LOD bias is out of range";
    }

    // LOD의 짝마다 하나다. 읽는 쪽이 LOD 수로 자리를 구한다.
    const usize lods = static_cast<usize>(TerrainMaxLodIndex(subsection)) + 1;
    if (!desc.mipToMipMaxDeltas.IsEmpty() &&
        desc.mipToMipMaxDeltas.Size() != lods * (lods - 1) / 2) {
        return "terrain mip-to-mip height delta count does not match the LOD count";
    }

    // UE 불변식: 분포 나눔수 ≥ 1.01이라 분포² > 1이고 LOD0² >
    // LOD1²다(LandscapeRender.cpp:1548·1559).
    if (desc.lod1ScreenSizeSquared < 0.0f ||
        desc.lod0ScreenSizeSquared <= desc.lod1ScreenSizeSquared ||
        desc.lastLodScreenSizeSquared < 0.0f || desc.lodOnePlusDistributionScalarSquared <= 1.0f ||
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

    if (const char* reason = VirtualTexturePrimitives::Violation(desc.virtualTexture)) {
        return reason;
    }

    if (desc.virtualTextureNumLods > TerrainMaxVirtualTextureLods ||
        static_cast<uint8>(desc.virtualTextureHeight) >
            static_cast<uint8>(RenderTerrainVirtualTextureHeight::PixelTriangle)) {
        return "a terrain virtual texture setting is out of range";
    }

    const RenderTerrainVirtualTextureEdit& edit = desc.virtualTextureEdit;
    const int32 lastVertex = static_cast<int32>(desc.componentSizeQuads);
    if (!edit.IsEmpty() &&
        (edit.min.x < 0 || edit.min.y < 0 || edit.max.x > lastVertex || edit.max.y > lastVertex)) {
        return "the edited terrain vertices are outside the component";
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

    return true;
}

void RenderTerrainTable::AddUsers(const TerrainRenderDesc& desc,
                                  RenderMaterialTable& materials) noexcept {
    for (const RenderMaterialId material : desc.materials) {
        if (!material.IsNull()) {
            materials.AddUser(material);
        }
    }
}

void RenderTerrainTable::RemoveUsers(const TerrainRenderDesc& desc,
                                     RenderMaterialTable& materials) noexcept {
    for (const RenderMaterialId material : desc.materials) {
        if (!material.IsNull()) {
            materials.RemoveUser(material);
        }
    }
}

Result<void> RenderTerrainTable::CopyDesc(Row& row, const TerrainRenderDesc& desc) noexcept {
    // 사본의 용량을 먼저 모두 확보한다(실패하면 행은 그대로다).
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

    if (auto reserved = row.heightBlocks.TryEnsureCapacity(desc.heightBlocks.Size()); !reserved) {
        return reserved;
    }

    const Span<const RenderVirtualTextureId> virtualTextures = desc.virtualTexture.textures;
    if (auto reserved = row.virtualTextures.TryEnsureCapacity(virtualTextures.Size()); !reserved) {
        return reserved;
    }

    // 머티리얼 목록 번호마다 고르기 칸 하나다. 목록이 바뀔 때만 처음부터 고른다(45.2.9 — heightmap
    // 갱신 같은 값 교체가 로그를 다시 내지 않는다). add는 칸을 비우고 들어오므로 늘 처음부터다.
    const usize choiceCount = desc.materials.Size();
    if (auto reserved = row.choices.TryEnsureCapacity(choiceCount); !reserved) {
        return reserved;
    }

    bool sameMaterials =
        row.choices.Size() == choiceCount && row.materials.Size() == desc.materials.Size();
    for (usize index = 0; sameMaterials && index < desc.materials.Size(); ++index) {
        sameMaterials = row.materials[index] == desc.materials[index];
    }

    if (!sameMaterials) {
        row.choices.Clear();
        while (row.choices.Size() < choiceCount) {
            (void)row.choices.TryPushBack(MaterialState{});
        }
    }

    row.materials.Clear();
    row.lodToMaterial.Clear();
    row.mipToMipMaxDeltas.Clear();
    row.heightBlocks.Clear();
    (void)row.materials.TryAppend(desc.materials);
    (void)row.lodToMaterial.TryAppend(desc.lodToMaterial);
    (void)row.mipToMipMaxDeltas.TryAppend(desc.mipToMipMaxDeltas);
    (void)row.heightBlocks.TryAppend(desc.heightBlocks);
    row.virtualTextures.Clear();
    (void)row.virtualTextures.TryAppend(virtualTextures);
    row.desc = desc;
    row.desc.materials = row.materials.View();
    row.desc.lodToMaterial = row.lodToMaterial.View();
    row.desc.mipToMipMaxDeltas = row.mipToMipMaxDeltas.View();
    row.desc.heightBlocks = row.heightBlocks.View();
    row.desc.virtualTexture.textures = row.virtualTextures.View();
    row.desc.weightmaps = {};
    // 행 배열이 자라면 행이 옮겨지므로 desc가 행 안의 값을 가리키지 않는다.
    row.desc.customPrimitiveData = {};
    row.customPrimitiveData.Reset(desc.customPrimitiveData, TerrainCustomDataFrame);
    row.sentFlags = (desc.visibleInMainPass ? RenderInstanceVisible : 0u) |
                    (desc.castShadow ? RenderInstanceCastShadow : 0u);
    row.negativeDeterminant = row.desc.localToWorld.Determinant() < 0.0;
    return Result<void>::Success();
}

void RenderTerrainTable::SyncGpuRow(Row& row, GpuScene& gpuScene) noexcept {
    GpuSceneExternalEntry entry = TerrainGpuEntry(row.desc);
    entry.worldOffsetExtent = row.worldOffsetExtent;
    entry.customPrimitiveData = row.customPrimitiveData.Current();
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
    bool changed = false;
    for (const RenderTerrainId id : changes.terrainRemoves) {
        if (!IsLive(id)) {
            Violation("remove", id, "terrain id is not live");
            continue;
        }

        Row& row = rows_[id.slot.index];
        editorDisplays_.Remove(id.slot.index, materials);
        RemoveUsers(row.desc, materials);
        if (row.gpuRow != NoTerrainGpuRow) {
            gpuScene.ReleaseExternalRow(row.gpuRow);
            row.gpuRow = NoTerrainGpuRow;
        }

        row.alive = false;
        --liveCount_;
        lodGroupsDirty_ = true;
        changed = true;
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

        row.choices.Clear();
        if (auto copied = CopyDesc(row, add.desc); !copied) {
            Log::Error(LogRenderer,
                       "Render terrain add dropped for terrain {Index}:{Generation}: {Error}",
                       index, add.id.slot.generation, ErrorCodeName(copied.Error()));
            continue;
        }

        row.generation = add.id.slot.generation;
        row.revision = ++revisionCounter_;
        row.alive = true;
        row.gpuRow = NoTerrainGpuRow;
        row.gpuDirty = false;
        row.sharedCellReported = false;
        AddUsers(row.desc, materials);
        ++liveCount_;
        lodGroupsDirty_ = true;
        changed = true;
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
        const bool regrouped = row.desc.lodGroupKey != update.desc.lodGroupKey ||
                               !(row.desc.gridCoord == update.desc.gridCoord);
        const uint32 sentFlags = row.sentFlags;
        const bool wasVisible = row.desc.visibleInMainPass;
        const bool castShadow = row.desc.castShadow;
        TerrainRenderDesc released;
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

        lodGroupsDirty_ = lodGroupsDirty_ || regrouped;
        changed = true;
        if (!update.onlyVirtualTextureEdit) {
            row.revision = ++revisionCounter_;
        } else if (row.sentFlags == sentFlags) {
            // SetMainPass가 정한 값을 잃으면 다시 정할 때 revision이 오른다.
            row.desc.visibleInMainPass = wasVisible;
            row.desc.castShadow = castShadow;
        }

        AddUsers(row.desc, materials);
        released.materials = oldMaterials.View();
        RemoveUsers(released, materials);
        SyncGpuRow(row, gpuScene);
    }

    for (const RenderTerrainEditorFlagsUpdate& update : changes.terrainEditorFlagUpdates) {
        if (!IsLive(update.id)) {
            Violation("editor flags update", update.id, "terrain id is not live");
            continue;
        }

        if ((update.editorFlags & ~RenderInstanceEditorSelectionMask) != 0) {
            Violation("editor flags update", update.id,
                      "the flags have bits that are not editor selection bits");
            continue;
        }

        // revision은 그대로 둔다. 선택은 그림자를 바꾸지 않는다(45.2.13절).
        Row& row = rows_[update.id.slot.index];
        row.desc.editorFlags = update.editorFlags;
        SyncGpuRow(row, gpuScene);
    }

    for (const RenderTerrainCustomPrimitiveDataUpdate& update :
         changes.terrainCustomPrimitiveDataUpdates) {
        if (!IsLive(update.id)) {
            Violation("custom primitive data update", update.id, "terrain id is not live");
            continue;
        }

        // revision은 그대로 둔다. 값을 읽는 쪽은 CustomPrimitiveDataHash를 견준다(58.6절).
        Row& row = rows_[update.id.slot.index];
        if (row.customPrimitiveData.Update(update.values, TerrainCustomDataFrame)) {
            SyncGpuRow(row, gpuScene);
        }
    }

    for (const RenderTerrainPolyteUpdate& update : changes.terrainPolyteUpdates) {
        if (!IsLive(update.id)) {
            Violation("Polyte update", update.id, "terrain id is not live");
            continue;
        }

        rows_[update.id.slot.index].desc.polyteInstance = update.instance;
    }

    for (const RenderTerrainEditorDisplayUpdate& update : changes.terrainEditorDisplayUpdates) {
        ApplyEditorDisplay(update, materials);
    }

    // GPU 행이 모자라 기다리던 component를 다시 잡는다(지형 component 수는 작다 — 전체를 본다).
    waitingCount_ = 0;
    for (Row& row : rows_) {
        if (row.alive && (row.gpuRow == NoTerrainGpuRow || row.gpuDirty)) {
            SyncGpuRow(row, gpuScene);
            waitingCount_ += row.gpuRow == NoTerrainGpuRow ? 1u : 0u;
        }
    }

    // 버퍼가 늘 수 있으면 한두 프레임 뒤에 행을 받는다(55.4절).
    const uint32 stuck = gpuScene.CanGrow() ? 0u : waitingCount_;
    if (stuck != 0 && stuck != reportedWaitingCount_) {
        Log::Error(LogRenderer,
                   "GPU Scene is full: {Waiting} terrain components wait for a row (capacity "
                   "{Capacity})",
                   stuck, gpuScene.Capacity());
    }

    reportedWaitingCount_ = stuck;

    // 격자를 만들지 못했으면 다음 적용이 다시 만들고, 그때 칸이 바뀐다.
    changeCount_ += changed || lodGroupsDirty_ ? 1u : 0u;
    worldOffsetsDirty_ = worldOffsetsDirty_ || changed;
    if (lodGroupsDirty_) {
        RebuildLodGroups();
    }
}

void RenderTerrainTable::UpdateWorldOffsets(const RenderMaterialTable& materials,
                                            GpuScene& gpuScene) noexcept {
    if (!worldOffsetsDirty_) {
        return;
    }

    worldOffsetsDirty_ = false;
    for (Row& row : rows_) {
        if (!row.alive) {
            continue;
        }

        bool active = false;
        bool animated = false;
        bool bounded = true;
        float extent = 0.0f;
        for (const RenderMaterialId id : row.desc.materials) {
            const RenderMaterial* const material = id.IsNull() ? nullptr : materials.Find(id);
            animated = animated || (material != nullptr && material->traits.animatesPixelShape);
            if (material == nullptr || !material->traits.usesWpo) {
                continue;
            }

            active = true;
            bounded = bounded && material->maxWorldPositionOffset > 0.0f;
            extent = math::Max(extent, material->maxWorldPositionOffset);
        }

        // 하나라도 끝을 모르면 자르지 않는다. 다른 머티리얼의 값으로 자르면 모양이 틀린다.
        extent = bounded ? extent : 0.0f;
        const bool changed = row.worldOffsetExtent != extent;
        row.worldOffsetActive = active;
        row.worldOffsetExtent = extent;
        row.animatesPixelShape = animated;
        if (changed) {
            SyncGpuRow(row, gpuScene);
        }
    }
}

bool RenderTerrainTable::SetMainPass(uint32 row, bool visible, bool castShadow) noexcept {
    Row& entry = rows_[row];
    if (entry.desc.visibleInMainPass == visible && entry.desc.castShadow == castShadow) {
        return false;
    }

    entry.desc.visibleInMainPass = visible;
    entry.desc.castShadow = castShadow;
    entry.revision = ++revisionCounter_;
    return true;
}

void RenderTerrainTable::ApplyEditorDisplay(const RenderTerrainEditorDisplayUpdate& update,
                                            RenderMaterialTable& materials) noexcept {
    if (!IsLive(update.id)) {
        Violation("editor display update", update.id, "terrain id is not live");
        return;
    }

    // null을 받지 않는다. 엔진 기본으로 바꿔 그리면 편집 표시가 지형을 덮어 버린다.
    bool live = true;
    for (const RenderMaterialId material : update.baseMaterials) {
        live = live && materials.Find(material) != nullptr;
    }

    for (const TerrainEditorOverlay& overlay : update.overlays) {
        live = live && materials.Find(overlay.material) != nullptr;
    }

    if (!live) {
        Violation("editor display update", update.id, "a display material id is not live");
        return;
    }

    if (auto set = editorDisplays_.Set(update.id.slot.index, update.baseMaterials, update.overlays,
                                       materials);
        !set) {
        // 보낸 쪽은 packet이 받아들여지면 앞 표시의 머티리얼을 놓는다. 앞 표시를 남기면 놓인
        // 머티리얼을 계속 쓰게 되므로 함께 없앤다.
        editorDisplays_.Remove(update.id.slot.index, materials);
        Log::Error(LogRenderer,
                   "Render terrain editor display dropped for terrain {Index}:{Generation}: "
                   "{Error}",
                   update.id.slot.index, update.id.slot.generation, ErrorCodeName(set.Error()));
    }
}

void RenderTerrainTable::RebuildLodGroups() noexcept {
    lodGroups_.Clear();
    lodCellCount_ = 0;
    const usize rowCount = rows_.Size();
    Array<uint32> order(*allocator_);
    Array<uint32> occupant(*allocator_);
    Result<void> reserved = Result<void>::Success();
    const auto ensure = [&reserved](auto& values, usize capacity) noexcept {
        if (reserved) {
            reserved = values.TryEnsureCapacity(capacity);
        }
    };
    ensure(order, liveCount_);
    ensure(lodGroups_, liveCount_);
    if (reserved && lodCells_.Size() != rowCount) {
        reserved = lodCells_.TryResize(rowCount);
    }

    if (reserved && lodGroupOf_.Size() != rowCount) {
        reserved = lodGroupOf_.TryResize(rowCount);
    }

    for (usize row = 0; row < lodCells_.Size(); ++row) {
        lodCells_[row] = NoTerrainLodCell;
    }

    if (!reserved) {
        Log::Error(LogRenderer, "Render terrain LOD groups were not rebuilt: {Error}",
                   ErrorCodeName(reserved.Error()));
        return;
    }

    // 키 → 행 번호 순으로 그룹을 모은다(같은 칸이면 행 번호가 작은 것을 그린다).
    for (uint32 row = 0; row < rowCount; ++row) {
        if (rows_[row].alive) {
            (void)order.TryPushBack(row);
        }
    }

    order.Sort([this](uint32 left, uint32 right) noexcept {
        const uint64 leftKey = rows_[left].desc.lodGroupKey;
        const uint64 rightKey = rows_[right].desc.lodGroupKey;
        return leftKey != rightKey ? leftKey < rightKey : left < right;
    });
    uint64 cellTotal = 0;
    for (usize begin = 0; begin < order.Size();) {
        const uint64 key = rows_[order[begin]].desc.lodGroupKey;
        IntVec2 low = rows_[order[begin]].desc.gridCoord;
        IntVec2 high = low;
        usize end = begin;
        for (; end < order.Size() && rows_[order[end]].desc.lodGroupKey == key; ++end) {
            const IntVec2 coord = rows_[order[end]].desc.gridCoord;
            low = IntVec2(math::Min(low.x, coord.x), math::Min(low.y, coord.y));
            high = IntVec2(math::Max(high.x, coord.x), math::Max(high.y, coord.y));
        }

        // 격자 좌표는 ±2^24 안이라(ValidateDesc) 폭·높이 곱이 uint64를 넘지 않는다.
        const uint64 width = static_cast<uint64>(static_cast<int64>(high.x) - low.x + 1);
        const uint64 height = static_cast<uint64>(static_cast<int64>(high.y) - low.y + 1);
        if (width > TerrainMaxLodCells || height > TerrainMaxLodCells ||
            cellTotal + width * height > TerrainMaxLodCells) {
            Log::Error(LogRenderer,
                       "Render terrain LOD group {Key} would bring the view LOD block to {Cells} "
                       "cells (limit {Limit}); its components are not drawn",
                       key, cellTotal + width * height, TerrainMaxLodCells);
            begin = end;
            continue;
        }

        TerrainLodGroup group;
        group.key = key;
        group.min = low;
        group.size = IntVec2(static_cast<int32>(width), static_cast<int32>(height));
        group.offset = static_cast<uint32>(cellTotal);
        const uint32 groupIndex = static_cast<uint32>(lodGroups_.Size());
        (void)lodGroups_.TryPushBack(group);
        for (usize at = begin; at < end; ++at) {
            const uint32 row = order[at];
            const IntVec2 coord = rows_[row].desc.gridCoord;
            lodCells_[row] = group.offset + static_cast<uint32>(coord.y - low.y) * group.size.x +
                             static_cast<uint32>(coord.x - low.x);
            lodGroupOf_[row] = groupIndex;
        }

        cellTotal += width * height;
        begin = end;
    }

    lodCellCount_ = static_cast<uint32>(cellTotal);
    // 같은 칸의 둘째 행은 그리지 않는다(UE는 한 칸에 하나 — 행 번호가 작은 것이 남는다).
    if (auto resized = occupant.TryResize(lodCellCount_); !resized) {
        Log::Error(LogRenderer, "Render terrain LOD groups were not rebuilt: {Error}",
                   ErrorCodeName(resized.Error()));
        lodGroups_.Clear();
        lodCellCount_ = 0;
        for (usize row = 0; row < lodCells_.Size(); ++row) {
            lodCells_[row] = NoTerrainLodCell;
        }

        return;
    }

    for (uint32 cell = 0; cell < lodCellCount_; ++cell) {
        occupant[cell] = NoTerrainLodCell;
    }

    for (uint32 row = 0; row < rowCount; ++row) {
        const uint32 cell = lodCells_[row];
        if (cell == NoTerrainLodCell) {
            continue;
        }

        if (occupant[cell] != NoTerrainLodCell) {
            lodCells_[row] = NoTerrainLodCell;
            if (rows_[row].sharedCellReported) {
                continue;
            }

            rows_[row].sharedCellReported = true;
            Log::Error(LogRenderer,
                       "Render terrain {Index} shares LOD group {Key} grid cell ({X}, {Y}) with "
                       "terrain {Other}; it is not drawn",
                       row, rows_[row].desc.lodGroupKey, rows_[row].desc.gridCoord.x,
                       rows_[row].desc.gridCoord.y, occupant[cell]);
            continue;
        }

        occupant[cell] = row;
        rows_[row].sharedCellReported = false;
    }

    lodGroupsDirty_ = false;
}

TerrainMaterialPick
RenderTerrainTable::ChooseMaterial(uint32 row, uint32 lod,
                                   const RenderMaterialTable& materials) const noexcept {
    const Row& entry = rows_[row];
    const TerrainRenderDesc& desc = entry.desc;
    const usize index = desc.lodToMaterial[lod];
    const RenderMaterialId own = desc.materials[index];
    const RenderMaterial* ownMaterial = own.IsNull() ? nullptr : materials.Find(own);
    TerrainMaterialPick pick;
    MaterialState state;
    if (ownMaterial != nullptr && ownMaterial->traits.domain != MaterialDomain::Surface &&
        ownMaterial->traits.domain != MaterialDomain::Volume) {
        // decal 등 표면이 아닌 머티리얼은 지형이 그릴 수 없다(메시와 같다 — 엔진 기본).
        state.verdict = RenderMaterialVerdict::Skip;
        state.reason = RenderMaterialReason::NotSurfaceDomain;
    } else if (ownMaterial != nullptr) {
        state.verdict = ownMaterial->verdict;
        state.reason = ownMaterial->reason;
    }

    const RenderMaterial* engineDefault = materials.FindEngineDefault();
    state.choice = ChooseSectionMaterial(ownMaterial, engineDefault, materials.HasContext());
    // 사용 대상에 지형이 없는 머티리얼은 머티리얼 전체를 엔진 기본으로 바꾼다(45.2.12절 TNR1d2 — UE
    // CheckMaterialUsage. 셰이더만 바꾸면 투명·물 pass에는 엔진 기본의 셰이더가 없다). 엔진 기본
    // 자신이면 바꿀 것이 없다 — 그리기가 Error를 낸다.
    if (state.choice == SectionMaterialChoice::Own && !ownMaterial->terrainReady &&
        own != materials.EngineDefault()) {
        state.verdict = RenderMaterialVerdict::Skip;
        state.reason = RenderMaterialReason::NoTerrainShaders;
        state.choice = ChooseSectionMaterial(nullptr, engineDefault, materials.HasContext());
    }

    const bool substituted = state.choice == SectionMaterialChoice::EngineDefault;
    const bool isDrawn = substituted || state.choice == SectionMaterialChoice::Own;
    const RenderMaterialId id = substituted ? materials.EngineDefault() : own;
    const RenderMaterial* material = substituted ? engineDefault : ownMaterial;
    // 하늘 머티리얼은 지형 표면이 될 수 없다(53.2절 FU2).
    state.isSky = isDrawn && SkyPassNeeded(material->traits);
    MaterialState& previous = entry.choices[index];
    if (state.isSky && !previous.isSky) {
        Log::Error(LogRenderer,
                   "Render terrain {Index}:{Generation} material {Material}:{MaterialGeneration} "
                   "is a sky material; terrain draws only surface materials",
                   row, entry.generation, id.slot.index, id.slot.generation);
    }

    if (state.verdict != previous.verdict || state.reason != previous.reason ||
        state.choice != previous.choice || state.isSky != previous.isSky) {
        if (state.choice == SectionMaterialChoice::MissingDefault) {
            Log::Error(LogRenderer,
                       "Render terrain {Index}:{Generation} needs the engine default material "
                       "({Reason}, material {Material}:{MaterialGeneration}) but it is not in the "
                       "material table or cannot be drawn",
                       row, entry.generation, RenderMaterialReasonName(state.reason),
                       own.slot.index, own.slot.generation);
        } else if (substituted && state.reason != RenderMaterialReason::Compiling &&
                   state.reason != RenderMaterialReason::CompileFailed) {
            Log::Warning(LogRenderer,
                         "Render terrain {Index}:{Generation} is drawn with the engine default "
                         "material: {Reason} (material {Material}:{MaterialGeneration})",
                         row, entry.generation, RenderMaterialReasonName(state.reason),
                         own.slot.index, own.slot.generation);
        } else if (state.choice == SectionMaterialChoice::Wait) {
            Log::Info(LogRenderer,
                      "Render terrain {Index}:{Generation} waits: {Reason} (material "
                      "{Material}:{MaterialGeneration})",
                      row, entry.generation, RenderMaterialReasonName(state.reason), own.slot.index,
                      own.slot.generation);
        }

        previous = state;
    }

    pick.reason = state.reason;
    if (state.choice == SectionMaterialChoice::Wait) {
        pick.outcome = TerrainMaterialOutcome::Wait;
        return pick;
    }

    if (!isDrawn || state.isSky) {
        return pick;
    }

    pick.outcome = TerrainMaterialOutcome::Draw;
    pick.id = id;
    pick.material = material;
    return pick;
}

void RenderTerrainTable::Clear(RenderMaterialTable& materials) noexcept {
    editorDisplays_.Clear(materials);
    for (Row& row : rows_) {
        if (row.alive) {
            RemoveUsers(row.desc, materials);
            row.alive = false;
            row.gpuRow = NoTerrainGpuRow;
        }
    }

    liveCount_ = 0;
    waitingCount_ = 0;
    RebuildLodGroups();
}

} // namespace rocks::render
