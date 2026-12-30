// 편집 표시의 갱신이다(Docs/Design/Terrain 7.8.4절): 어느 component의 표시를 언제 다시 정하는지.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainDisplayBrushTexture.h"
#include "TerrainDisplayScene.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>

namespace rocks::terrain {

namespace {

// 붓 상자를 int32로 바꾸기 전에 자르는 값이다(지형 좌표는 이보다 훨씬 작다).
constexpr double DisplayBrushLimit = 1.0e9;
constexpr double DisplayHalfTexel = 0.5;
// 되풀이하는 그림의 ImageClip이다(make_terrain_editor.py의 NO_CLIP).
constexpr float DisplayNoClip = 1.0e9f;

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
    return IsEditModeOnly(inputs.viewMode) && !inputs.toolsActive ? TerrainViewMode::Normal
                                                                  : inputs.viewMode;
}

TerrainDisplayBrush DisplayShownBrush(const TerrainWorldDisplay::Inputs& inputs) noexcept {
    if (!inputs.toolsActive || inputs.brushTerrain == Guid{}) {
        return TerrainDisplayBrush::None;
    }

    if (inputs.circle.HasValue()) {
        return inputs.circle->image ? TerrainDisplayBrush::Image : TerrainDisplayBrush::Circle;
    }

    return inputs.canPaintComponents ? TerrainDisplayBrush::Components
                                     : TerrainDisplayBrush::RefusedComponents;
}

// 그림의 자리를 머티리얼의 UV로 바꾼다. UV는 렌더 텍스처를 줄여도 같다.
void DisplayImageVectors(const TerrainBrushDisplay& brush,
                         TerrainDisplayMaterialKey& key) noexcept {
    const TerrainImagePlacement& placed = brush.placement;
    const double width = static_cast<double>(placed.size.x);
    const double height = static_cast<double>(placed.size.y);
    Vec2d texel = placed.TexelAt(
        Vec2d(static_cast<double>(brush.center.x), static_cast<double>(brush.center.y)));
    LinearColor clip(-DisplayNoClip, -DisplayNoClip, DisplayNoClip, DisplayNoClip);
    if (placed.repeats) {
        texel = Vec2d(TerrainImagePlacement::Wrap(texel.x, placed.size.x),
                      TerrainImagePlacement::Wrap(texel.y, placed.size.y));
    } else {
        // 끝 texel의 가운데까지다(TerrainImagePlacement::Covers).
        const float halfU = static_cast<float>(DisplayHalfTexel / width);
        const float halfV = static_cast<float>(DisplayHalfTexel / height);
        clip = LinearColor(halfU, halfV, 1.0f - halfU, 1.0f - halfV);
    }

    key.vectorCount = 4;
    key.vectors[1] =
        LinearColor(static_cast<float>((texel.x + DisplayHalfTexel) / width),
                    static_cast<float>((texel.y + DisplayHalfTexel) / height), 0.0f, 0.0f);
    key.vectors[2] = LinearColor(
        static_cast<float>(placed.axisX.x / width), static_cast<float>(placed.axisX.y / height),
        static_cast<float>(placed.axisY.x / width), static_cast<float>(placed.axisY.y / height));
    key.vectors[3] = clip;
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
                      .brush = DisplayShownBrush(inputs),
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

    ReleaseUnusedBrushes(frame);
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
    ReleaseBrush(scene, materials, circleBrush_);
    ReleaseBrush(scene, materials, imageBrush_);
    ReportFailures();
}

void TerrainDisplayScene::UpdateBrushMaterial(const Frame& frame) noexcept {
    BrushMaterial* material = FindBrushMaterial(frame.brush);
    if (material == nullptr) {
        return;
    }

    // 연결이 바뀌면 삽입 텍스처의 값이 지워지므로 그림을 다시 준다.
    const bool hasImage =
        frame.brush != TerrainDisplayBrush::Image || brushTexture_.connection == frame.connection;
    const bool settled = brushFailed_ ? !frame.refresh : !material->id.IsNull() && hasImage;
    if (settled && !frame.brushChanged) {
        return;
    }

    auto applied = ApplyBrush(frame, frame.inputs.circle.Value(), *material);
    brushFailed_ = !applied;
    if (!applied) {
        NoteFailure(applied.Error());
    }
}

Result<void> TerrainDisplayScene::ApplyBrush(const Frame& frame, const TerrainBrushDisplay& brush,
                                             BrushMaterial& material) noexcept {
    TerrainDisplayMaterialKey key;
    key.material = TerrainDisplayMaterial::Brush;
    key.vectorCount = 1;
    key.vectors[0] = LinearColor(brush.center.x, brush.center.y, 0.0f, 0.0f);
    key.scalarCount = 4;
    key.scalars[0] = brush.radius;
    key.scalars[1] = brush.falloff;
    key.scalars[2] = static_cast<float>(brush.shape);
    key.scalars[3] = brush.canPaint ? 1.0f : 0.0f;
    if (!brush.image) {
        return TerrainDisplayMaterialCache::Apply(frame.materials, frame.names, key, material.id);
    }

    TerrainDisplayTextureUse next;
    next.texture = brushTexture_.texture;
    if (brushImage_.Get() != brush.image.Get()) {
        auto made = MakeTerrainBrushTexture(*brush.image);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        next.texture = Move(made.Value());
    }

    if (auto acquired = next.texture->Acquire(frame.scene); !acquired) {
        return acquired;
    }

    next.connection = frame.connection;
    key.material = TerrainDisplayMaterial::ImageBrush;
    DisplayImageVectors(brush, key);
    key.textureCount = 1;
    key.textures[0] = next.texture->RenderTexture();
    auto applied =
        TerrainDisplayMaterialCache::Apply(frame.materials, frame.names, key, material.id);
    if (!applied) {
        // 머티리얼은 아직 앞 텍스처를 가리킬 수 있다.
        next.texture->Release(&frame.scene, next.connection);
        return applied;
    }

    if (brushTexture_.connection != 0) {
        brushTexture_.texture->Release(&frame.scene, brushTexture_.connection);
    }

    brushImage_ = brush.image;
    brushTexture_ = Move(next);
    return applied;
}

TerrainDisplayScene::BrushMaterial*
TerrainDisplayScene::FindBrushMaterial(TerrainDisplayBrush brush) noexcept {
    switch (brush) {
    case TerrainDisplayBrush::Circle:
        return &circleBrush_;
    case TerrainDisplayBrush::Image:
        return &imageBrush_;
    case TerrainDisplayBrush::None:
    case TerrainDisplayBrush::Components:
    case TerrainDisplayBrush::RefusedComponents:
        break;
    }

    return nullptr;
}

void TerrainDisplayScene::ReleaseUnusedBrushes(const Frame& frame) noexcept {
    const BrushMaterial* shown = FindBrushMaterial(frame.brush);
    for (BrushMaterial* material : {&circleBrush_, &imageBrush_}) {
        if (material != shown && material->users == 0) {
            ReleaseBrush(&frame.scene, &frame.materials, *material);
        }
    }
}

void TerrainDisplayScene::ReleaseBrush(RenderTerrainScene* scene, RenderMaterialScene* materials,
                                       BrushMaterial& material) noexcept {
    if (materials != nullptr && !material.id.IsNull()) {
        materials->ReleaseRuntimeMaterial(material.id);
    }

    material.id = RuntimeMaterialId{};
    if (&material == &imageBrush_ && brushTexture_.connection != 0) {
        brushTexture_.texture->Release(scene, brushTexture_.connection);
        brushTexture_.connection = 0;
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
                                       const TerrainDisplayComponent& entry) noexcept {
    if (frame.brush == TerrainDisplayBrush::None || frame.inputs.brushTerrain != terrain.guid) {
        return false;
    }

    const BrushMaterial* material = FindBrushMaterial(frame.brush);
    if (material == nullptr) {
        return frame.inputs.brushComponents.Contains(entry.component);
    }

    return !material->id.IsNull() && entry.key.x >= terrain.brushMin.x &&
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
        if (entry.brush != TerrainDisplayBrush::None) {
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
    const bool listed = entry.brush != TerrainDisplayBrush::None;
    Show(frame, terrain, info, entry);
    const bool isBrushed = entry.brush != TerrainDisplayBrush::None;
    if (isBrushed == listed) {
        return;
    }

    if (isBrushed) {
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
    // 값만 바뀌었으므로 손대지 않는다. 단, 붓의 종류가 바뀌면 머티리얼이 다르다.
    usize kept = 0;
    for (usize at = 0; at < terrain.brushed.Size(); ++at) {
        const uint32 index = terrain.brushed[at];
        TerrainDisplayComponent& entry = terrain.components[index];
        if (!IsUnderBrush(frame, terrain, entry) || entry.brush != frame.brush) {
            Show(frame, terrain, info, entry);
        }

        if (entry.brush != TerrainDisplayBrush::None) {
            terrain.brushed[kept++] = index;
        }
    }

    (void)terrain.brushed.TryResize(kept);
    for (const uint32 index : brushNext_) {
        const TerrainDisplayComponent& entry = terrain.components[index];
        if (entry.brush == TerrainDisplayBrush::None && IsUnderBrush(frame, terrain, entry)) {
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
    if (BrushMaterial* material = FindBrushMaterial(entry.brush)) {
        --material->users;
    }

    entry.brush = TerrainDisplayBrush::None;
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
