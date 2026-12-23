// 편집 표시의 갱신이다(Docs/Design/Terrain 7.8.4절): 어느 component의 표시를 언제 다시 정하는지.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainDisplayScene.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>

namespace rocks::terrain {

namespace {

// 붓 상자를 int32로 바꾸기 전에 자르는 값이다(지형 좌표는 이보다 훨씬 작다).
constexpr double DisplayBrushLimit = 1.0e9;

int32 DisplayFloorDivide(int32 value, int32 divisor) noexcept {
    const int32 quotient = value / divisor;
    return value % divisor < 0 ? quotient - 1 : quotient;
}

int32 DisplayFloorVertex(double value) noexcept {
    return static_cast<int32>(
        math::Floor(math::Clamp(value, -DisplayBrushLimit, DisplayBrushLimit)));
}

int32 DisplayCeilVertex(double value) noexcept {
    return static_cast<int32>(
        math::Ceil(math::Clamp(value, -DisplayBrushLimit, DisplayBrushLimit)));
}

TerrainViewMode DisplayShownMode(const TerrainWorldDisplay::Inputs& inputs) noexcept {
    const bool toolOnly = inputs.viewMode == TerrainViewMode::LayerDebug ||
                          inputs.viewMode == TerrainViewMode::LayerContribution;
    return toolOnly && !inputs.toolsActive ? TerrainViewMode::Normal : inputs.viewMode;
}

} // namespace

void TerrainDisplayScene::Update(const TerrainWorldDisplay::Inputs& inputs,
                                 RenderTerrainScene& scene,
                                 RenderMaterialScene& materials) noexcept {
    const TerrainWorldSubsystem* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    const Frame frame{.inputs = inputs,
                      .scene = scene,
                      .materials = materials,
                      .names = *world_.Objects().Names(),
                      .connection = scene.ConnectionSerial(),
                      .mode = DisplayShownMode(inputs),
                      .refresh = connection_ != scene.ConnectionSerial() ||
                                 stateRevision_ != inputs.stateRevision ||
                                 (inputs.viewMode == TerrainViewMode::LayerUsage &&
                                  colorRevision_ != inputs.colorRevision),
                      .brushChanged = brushRevision_ != inputs.brushRevision};
    ROCKS_ASSERT(frame.connection != 0);
    shown_ = 0;
    failures_ = 0;
    reported_ = reported_ && !frame.refresh;
    if (colorRevision_ != inputs.colorRevision) {
        layerColors_.Clear();
        warnedLayerColor_ = false;
        colorRevision_ = inputs.colorRevision;
    }

    UpdateBrushMaterial(frame);
    // 걷는 것이 먼저다. component가 다른 지형으로 옮겨 갔거나 undo로 같은 handle이 돌아왔으면 뒤에
    // 걷을 때 새 표시까지 지워진다.
    SyncTerrains(frame, *subsystem);
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const TerrainInfo& info = subsystem->InfoAt(index);
        if (TerrainState* terrain = Find(info)) {
            ShowTerrain(frame, *terrain, info);
        }
    }

    if (!(inputs.toolsActive && inputs.circle.HasValue()) && brushMaterialUsers_ == 0 &&
        !brushMaterial_.IsNull()) {
        materials.ReleaseRuntimeMaterial(brushMaterial_);
        brushMaterial_ = RuntimeMaterialId{};
    }

    connection_ = frame.connection;
    stateRevision_ = inputs.stateRevision;
    brushRevision_ = inputs.brushRevision;
    ReportFailures();
}

void TerrainDisplayScene::Clear() noexcept {
    failures_ = 0;
    reported_ = false;
    RenderTerrainScene* scene = world_.GetRenderTerrainScene();
    RenderMaterialScene* materials = world_.GetRenderMaterialScene();
    for (TerrainState& terrain : terrains_) {
        for (TerrainDisplayComponent& entry : terrain.components) {
            Drop(scene, materials, entry);
        }
    }

    terrains_.Clear();
    if (materials != nullptr && !brushMaterial_.IsNull()) {
        materials->ReleaseRuntimeMaterial(brushMaterial_);
    }

    brushMaterial_ = RuntimeMaterialId{};
    ReportFailures();
}

void TerrainDisplayScene::UpdateBrushMaterial(const Frame& frame) noexcept {
    if (!frame.inputs.toolsActive || !frame.inputs.circle.HasValue()) {
        return;
    }

    const bool settled = brushFailed_ ? !frame.refresh : !brushMaterial_.IsNull();
    if (settled && !frame.brushChanged) {
        return;
    }

    const TerrainBrushDisplay& brush = frame.inputs.circle.Value();
    TerrainDisplayMaterialKey key;
    key.material = TerrainDisplayMaterial::Brush;
    key.vectorCount = 1;
    key.vectors[0] = LinearColor(brush.center.x, brush.center.y, 0.0f, 0.0f);
    key.scalarCount = 4;
    key.scalars[0] = brush.radius;
    key.scalars[1] = brush.falloff;
    key.scalars[2] = static_cast<float>(brush.shape);
    key.scalars[3] = brush.canPaint ? 1.0f : 0.0f;
    auto applied =
        TerrainDisplayMaterialCache::Apply(frame.materials, frame.names, key, brushMaterial_);
    brushFailed_ = !applied;
    if (!applied) {
        NoteFailure(applied.Error());
    }
}

void TerrainDisplayScene::SyncTerrains(const Frame& frame,
                                       const TerrainWorldSubsystem& subsystem) noexcept {
    for (TerrainState& terrain : terrains_) {
        terrain.found = false;
    }

    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        if (TerrainState* terrain = Find(subsystem.InfoAt(index))) {
            terrain->found = true;
        }
    }

    for (usize index = terrains_.Size(); index > 0; --index) {
        TerrainState& terrain = terrains_[index - 1];
        if (terrain.found) {
            continue;
        }

        for (TerrainDisplayComponent& entry : terrain.components) {
            Drop(&frame.scene, &frame.materials, entry);
        }

        (void)terrains_.TryRemoveAt(index - 1);
    }

    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        const TerrainInfo& info = subsystem.InfoAt(index);
        TerrainState* terrain = Find(info);
        if (terrain == nullptr) {
            if (addFailedSerial_ == info.Serial() &&
                addFailedState_ == frame.inputs.stateRevision) {
                continue;
            }

            auto added = Add(info);
            if (!added) {
                addFailedSerial_ = info.Serial();
                addFailedState_ = frame.inputs.stateRevision;
                NoteFailure(added.Error());
                continue;
            }

            terrain = added.Value();
        }

        terrain->refresh = frame.refresh;
        if (terrain->componentsRevision == info.ComponentsRevision() &&
            !(terrain->syncFailed && frame.refresh)) {
            continue;
        }

        // 실패해도 번호는 적는다. 같은 입력으로 프레임마다 다시 하지 않는다.
        terrain->componentsRevision = info.ComponentsRevision();
        terrain->refresh = true;
        auto synced = SyncComponents(frame, *terrain, info);
        terrain->syncFailed = !synced;
        if (!synced) {
            NoteFailure(synced.Error());
        }
    }
}

void TerrainDisplayScene::ShowTerrain(const Frame& frame, TerrainState& terrain,
                                      const TerrainInfo& info) noexcept {
    const uint64 selection = info.Selection().Revision();
    const bool selectionChanged = terrain.selectionRevision != selection;
    terrain.selectionRevision = selection;
    if (terrain.refresh || frame.brushChanged) {
        PlaceBrush(frame, terrain, info);
    }

    if (terrain.refresh) {
        ShowAll(frame, terrain, info);
        return;
    }

    if (frame.brushChanged) {
        ShowBrush(frame, terrain, info);
    }

    const bool scans =
        frame.mode != TerrainViewMode::Normal && frame.mode != TerrainViewMode::WireframeOnTop;
    if (scans || selectionChanged) {
        ShowStale(frame, terrain, info, selectionChanged);
    }
}

TerrainDisplayScene::TerrainState* TerrainDisplayScene::Find(const TerrainInfo& info) noexcept {
    // 같은 GUID라도 색인이 다시 만들어졌으면 다른 지형이다.
    for (TerrainState& terrain : terrains_) {
        if (terrain.serial == info.Serial()) {
            return &terrain;
        }
    }

    return nullptr;
}

Result<TerrainDisplayScene::TerrainState*>
TerrainDisplayScene::Add(const TerrainInfo& info) noexcept {
    auto texels = TerrainComponentTexels::Create(info.SubsectionSizeQuads(), info.NumSubsections());
    if (!texels) {
        return Result<TerrainState*>::Failure(texels.Error());
    }

    TerrainState added;
    added.guid = info.TerrainGuid();
    added.serial = info.Serial();
    added.texels = texels.Value();
    if (auto pushed = terrains_.TryPushBack(Move(added)); !pushed) {
        return Result<TerrainState*>::Failure(pushed.Error());
    }

    return Result<TerrainState*>::Success(&terrains_.Last());
}

Result<void> TerrainDisplayScene::SyncComponents(const Frame& frame, TerrainState& terrain,
                                                 const TerrainInfo& info) noexcept {
    Array<ObjectHandle> ordered(TerrainAllocator());
    if (auto read = info.ComponentsInRowMajorOrder(ordered); !read) {
        return read;
    }

    Array<TerrainDisplayComponent> components(TerrainAllocator());
    if (auto reserved = components.TryReserve(ordered.Size()); !reserved) {
        return reserved;
    }

    HashMap<ObjectHandle, uint32> indices(TerrainAllocator());
    if (auto reserved = indices.Reserve(ordered.Size()); !reserved) {
        return reserved;
    }

    // 붓 목록은 ShowAll이 다시 채운다. 자리를 여기서 잡아 그때 실패하지 않게 한다.
    if (auto reserved = terrain.brushed.TryReserve(ordered.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle handle : ordered) {
        const Optional<IntVec2> key = info.ComponentKey(handle);
        const uint32* previous = terrain.indices.Find(handle);
        TerrainDisplayComponent entry;
        if (previous != nullptr) {
            entry = Move(terrain.components[*previous]);
            terrain.components[*previous].component = ObjectHandle{};
        }

        if (previous == nullptr || entry.key != key.Value()) {
            entry.component = handle;
            entry.key = key.Value();
            // 자리가 바뀌면 영역 값도 다른 곳의 것이다.
            entry.regionStored = 0;
        }

        const uint32 index = static_cast<uint32>(components.Size());
        const bool kept =
            components.TryPushBack(Move(entry)).IsOk() && indices.Insert(handle, index).IsOk();
        ROCKS_ASSERT(kept);
    }

    for (TerrainDisplayComponent& entry : terrain.components) {
        if (entry.component != ObjectHandle{}) {
            Drop(&frame.scene, &frame.materials, entry);
        }
    }

    terrain.components = Move(components);
    terrain.indices = Move(indices);
    return Result<void>::Success();
}

void TerrainDisplayScene::PlaceBrush(const Frame& frame, TerrainState& terrain,
                                     const TerrainInfo& info) const noexcept {
    terrain.brushMin = IntVec2(0, 0);
    terrain.brushMax = IntVec2(-1, -1);
    if (!frame.inputs.toolsActive || !frame.inputs.circle.HasValue() ||
        frame.inputs.brushTerrain != terrain.guid) {
        return;
    }

    const TerrainBrushDisplay& brush = frame.inputs.circle.Value();
    const double radius = brush.radius;
    const double centerX = brush.center.x;
    const double centerY = brush.center.y;
    const int32 quads = info.ComponentSizeQuads();
    // UE CalcComponentIndicesOverlap이다. 경계 정점은 앞 component도 그리므로 하나 앞에서 나눈다.
    terrain.brushMin = IntVec2(DisplayFloorDivide(DisplayFloorVertex(centerX - radius) - 1, quads),
                               DisplayFloorDivide(DisplayFloorVertex(centerY - radius) - 1, quads));
    terrain.brushMax = IntVec2(DisplayFloorDivide(DisplayCeilVertex(centerX + radius) - 1, quads),
                               DisplayFloorDivide(DisplayCeilVertex(centerY + radius) - 1, quads));
}

bool TerrainDisplayScene::IsUnderBrush(const Frame& frame, const TerrainState& terrain,
                                       const TerrainDisplayComponent& entry) const noexcept {
    if (!frame.inputs.toolsActive || frame.inputs.brushTerrain != terrain.guid) {
        return false;
    }

    if (!frame.inputs.circle.HasValue()) {
        return frame.inputs.brushComponents.Contains(entry.component);
    }

    return !brushMaterial_.IsNull() && entry.key.x >= terrain.brushMin.x &&
           entry.key.x <= terrain.brushMax.x && entry.key.y >= terrain.brushMin.y &&
           entry.key.y <= terrain.brushMax.y;
}

bool TerrainDisplayScene::IsStale(const Frame& frame, const TerrainDisplayComponent& entry,
                                  const TerrainInfo& info, bool selectionChanged) noexcept {
    if (selectionChanged) {
        const TerrainSelection& selection = info.Selection();
        if (selection.RegionRevision(entry.key) != entry.regionSeen ||
            selection.IsComponentSelected(entry.component) != entry.selectedSeen) {
            return true;
        }
    }

    if (frame.mode == TerrainViewMode::LayerContribution) {
        return info.EditRevision(entry.component) != entry.editSeen;
    }

    if (frame.mode == TerrainViewMode::Normal || frame.mode == TerrainViewMode::WireframeOnTop) {
        return false;
    }

    auto stale =
        world_.With<TerrainComponent>(entry.component, [&](TerrainComponent& component) noexcept {
            return frame.mode == TerrainViewMode::Lod
                       ? component.forcedLod != entry.forcedLodSeen
                       : component.Weightmaps().Get() != entry.weightmapsSeen.Get();
        });
    return stale && stale.Value();
}

void TerrainDisplayScene::ShowAll(const Frame& frame, TerrainState& terrain,
                                  const TerrainInfo& info) noexcept {
    terrain.brushed.Clear();
    for (usize index = 0; index < terrain.components.Size(); ++index) {
        TerrainDisplayComponent& entry = terrain.components[index];
        Show(frame, terrain, info, entry);
        if (entry.brushed) {
            // SyncComponents가 component 수만큼 자리를 잡아 두었다.
            const bool kept = terrain.brushed.TryPushBack(static_cast<uint32>(index)).IsOk();
            ROCKS_ASSERT(kept);
        }
    }
}

void TerrainDisplayScene::ShowStale(const Frame& frame, TerrainState& terrain,
                                    const TerrainInfo& info, bool selectionChanged) noexcept {
    for (usize index = 0; index < terrain.components.Size(); ++index) {
        if (IsStale(frame, terrain.components[index], info, selectionChanged)) {
            ShowTracked(frame, terrain, info, static_cast<uint32>(index));
        }
    }
}

void TerrainDisplayScene::ShowTracked(const Frame& frame, TerrainState& terrain,
                                      const TerrainInfo& info, uint32 index) noexcept {
    TerrainDisplayComponent& entry = terrain.components[index];
    const bool listed = entry.brushed;
    Show(frame, terrain, info, entry);
    if (entry.brushed == listed) {
        return;
    }

    if (entry.brushed) {
        // 한 번씩만 들어가므로 component 수를 넘지 않는다(자리는 SyncComponents가 잡았다).
        const bool pushed = terrain.brushed.TryPushBack(index).IsOk();
        ROCKS_ASSERT(pushed);
        return;
    }

    for (usize at = 0; at < terrain.brushed.Size(); ++at) {
        if (terrain.brushed[at] == index) {
            (void)terrain.brushed.TryRemoveAt(at);
            return;
        }
    }
}

void TerrainDisplayScene::ShowBrush(const Frame& frame, TerrainState& terrain,
                                    const TerrainInfo& info) noexcept {
    brushNext_.Clear();
    Result<void> gathered = brushNext_.TryReserve(terrain.brushed.Size());
    const auto gather = [&](ObjectHandle component) noexcept {
        const uint32* index = terrain.indices.Find(component);
        if (index != nullptr && gathered) {
            gathered = brushNext_.TryPushBack(*index);
        }
    };

    if (frame.inputs.toolsActive && frame.inputs.brushTerrain == terrain.guid) {
        IntVec2 boundsMin{};
        IntVec2 boundsMax{};
        if (!frame.inputs.circle.HasValue()) {
            frame.inputs.brushComponents.ForEach(gather);
        } else if (info.ComponentBounds(boundsMin, boundsMax)) {
            const int32 lastX = math::Min(boundsMax.x, terrain.brushMax.x);
            const int32 lastY = math::Min(boundsMax.y, terrain.brushMax.y);
            for (int32 y = math::Max(boundsMin.y, terrain.brushMin.y); y <= lastY; ++y) {
                for (int32 x = math::Max(boundsMin.x, terrain.brushMin.x); x <= lastX; ++x) {
                    gather(info.FindComponent(IntVec2(x, y)));
                }
            }
        }
    }

    if (!gathered) {
        NoteFailure(gathered.Error());
        return;
    }

    // 떠난 component를 지우고, 새로 걸친 component에 보인다. 그대로 걸친 component는 머티리얼의
    // 값만 바뀌었으므로 손대지 않는다. 단, 원형 붓과 component 붓은 머티리얼이 다르다.
    usize kept = 0;
    for (usize at = 0; at < terrain.brushed.Size(); ++at) {
        const uint32 index = terrain.brushed[at];
        TerrainDisplayComponent& entry = terrain.components[index];
        if (!IsUnderBrush(frame, terrain, entry) ||
            entry.usesBrushMaterial != frame.inputs.circle.HasValue()) {
            Show(frame, terrain, info, entry);
        }

        if (entry.brushed) {
            terrain.brushed[kept++] = index;
        }
    }

    (void)terrain.brushed.TryResize(kept);
    for (const uint32 index : brushNext_) {
        const TerrainDisplayComponent& entry = terrain.components[index];
        if (!entry.brushed && IsUnderBrush(frame, terrain, entry)) {
            ShowTracked(frame, terrain, info, index);
        }
    }
}

void TerrainDisplayScene::Drop(RenderTerrainScene* scene, RenderMaterialScene* materials,
                               TerrainDisplayComponent& entry) noexcept {
    // 이미 파괴된 component면 치울 표시가 없다.
    Result<void> cleared = Result<void>::Success();
    (void)world_.With<TerrainComponent>(entry.component, [&](TerrainComponent& component) noexcept {
        if (!component.EditorDisplay().IsEmpty()) {
            cleared = component.SetEditorDisplay({}, {});
        }
    });
    if (!cleared) {
        NoteFailure(cleared.Error());
    }

    ReleaseUses(scene, materials, entry.materials.View(), entry.weightmaps.View());
    entry.materials.Clear();
    entry.weightmaps.Clear();
    ReleaseData(scene, entry);
    brushMaterialUsers_ -= entry.usesBrushMaterial ? 1 : 0;
    entry.usesBrushMaterial = false;
    entry.brushed = false;
}

void TerrainDisplayScene::NoteFailure(ErrorCode error) noexcept {
    firstFailure_ = failures_ == 0 ? error : firstFailure_;
    ++failures_;
}

void TerrainDisplayScene::ReportFailures() noexcept {
    if (failures_ == 0) {
        // 한 번이라도 성공했으면 다음 실패는 새 일이다.
        reported_ = reported_ && shown_ == 0;
        return;
    }

    // 붓을 끄는 동안 프레임마다 실패할 수 있어 한 번만 알린다.
    if (!reported_) {
        Log::Error(LogTerrainTools,
                   "The editor display of {Count} terrain components could not be updated and "
                   "stays as it was: {Error}",
                   failures_, ErrorCodeName(firstFailure_));
    }

    reported_ = true;
}

} // namespace rocks::terrain

#endif // ROCKS_WITH_EDITOR_DATA
