// World 하나의 지형 편집 표시 입력이다(Docs/Design/Terrain 7.8.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainDisplayScene.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>

namespace rocks {

TerrainWorldDisplay::TerrainWorldDisplay(World& world, TerrainLayerColorSource& colors) noexcept
    : world_(world), colors_(colors) {
}

TerrainWorldDisplay::~TerrainWorldDisplay() {
    Clear();
}

void TerrainWorldDisplay::SetViewMode(TerrainViewMode mode) noexcept {
    if (inputs_.viewMode != mode) {
        inputs_.viewMode = mode;
        ++inputs_.stateRevision;
    }
}

void TerrainWorldDisplay::SetToolsActive(bool active) noexcept {
    if (inputs_.toolsActive != active) {
        inputs_.toolsActive = active;
        ++inputs_.stateRevision;
    }
}

void TerrainWorldDisplay::SetToolDisplay(const TerrainToolDisplay& display) noexcept {
    if (inputs_.tool != display) {
        inputs_.tool = display;
        ++inputs_.stateRevision;
    }
}

namespace {

bool DisplayIsFinite(const Vec2d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y);
}

bool DisplayCanShowImage(const TerrainBrushDisplay& brush) noexcept {
    const TerrainImagePlacement& placed = brush.placement;
    return placed.size == brush.image->Size() && DisplayIsFinite(placed.center) &&
           DisplayIsFinite(placed.texel) && DisplayIsFinite(placed.axisX) &&
           DisplayIsFinite(placed.axisY);
}

} // namespace

Result<void> TerrainWorldDisplay::SetBrush(const Guid& terrainGuid,
                                           const TerrainBrushDisplay& brush) noexcept {
    const bool valid = terrainGuid != Guid{} && math::IsFinite(brush.center.x) &&
                       math::IsFinite(brush.center.y) && math::IsFinite(brush.radius) &&
                       brush.radius > 0.0f && brush.falloff >= 0.0f && brush.falloff <= 1.0f &&
                       brush.shape <= TerrainBrushShape::Tip &&
                       (!brush.image || DisplayCanShowImage(brush));
    if (!valid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs_.brushTerrain == terrainGuid && inputs_.circle.HasValue() &&
        inputs_.circle.Value() == brush) {
        return Result<void>::Success();
    }

    inputs_.brushComponents.Clear();
    inputs_.brushTerrain = terrainGuid;
    inputs_.circle = brush;
    ++inputs_.brushRevision;
    return Result<void>::Success();
}

Result<void> TerrainWorldDisplay::SetComponentBrush(const Guid& terrainGuid,
                                                    Span<const ObjectHandle> components,
                                                    bool canPaint) noexcept {
    bool valid = terrainGuid != Guid{};
    bool same = inputs_.brushTerrain == terrainGuid && !inputs_.circle.HasValue() &&
                inputs_.canPaintComponents == canPaint;
    for (const ObjectHandle component : components) {
        valid = valid && component != ObjectHandle{};
        same = same && inputs_.brushComponents.Contains(component);
    }

    if (!valid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    HashSet<ObjectHandle> next(TerrainAllocator());
    if (auto reserved = next.Reserve(components.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle component : components) {
        if (auto added = next.Add(component); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    if (same && next.Count() == inputs_.brushComponents.Count()) {
        return Result<void>::Success();
    }

    inputs_.circle = NullOpt;
    inputs_.brushTerrain = terrainGuid;
    inputs_.brushComponents = Move(next);
    inputs_.canPaintComponents = canPaint;
    ++inputs_.brushRevision;
    return Result<void>::Success();
}

void TerrainWorldDisplay::ClearBrush() noexcept {
    if (inputs_.brushTerrain == Guid{}) {
        return;
    }

    inputs_.brushTerrain = Guid{};
    inputs_.circle = NullOpt;
    inputs_.brushComponents.Clear();
    ++inputs_.brushRevision;
}

Result<void> TerrainWorldDisplay::SetLayerDebugChannels(const Guid& terrainGuid, Name layerName,
                                                        uint8 channels) noexcept {
    if (terrainGuid == Guid{} || layerName == Name{} ||
        channels > (RedChannel | GreenChannel | BlueChannel)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < inputs_.debugChannels.Size(); ++index) {
        LayerChannels& layer = inputs_.debugChannels[index];
        if (layer.terrain != terrainGuid || layer.layerName != layerName) {
            continue;
        }

        if (layer.channels == channels) {
            return Result<void>::Success();
        }

        ++inputs_.stateRevision;
        if (channels != 0) {
            layer.channels = channels;
            return Result<void>::Success();
        }

        return inputs_.debugChannels.TryRemoveAt(index);
    }

    if (channels == 0) {
        return Result<void>::Success();
    }

    if (auto added =
            inputs_.debugChannels.TryPushBack(LayerChannels{terrainGuid, layerName, channels});
        !added) {
        return added;
    }

    ++inputs_.stateRevision;
    return Result<void>::Success();
}

void TerrainWorldDisplay::SetContribution(const Guid& terrainGuid,
                                          const TerrainContributionTarget& target) noexcept {
    if (inputs_.contributionTerrain == terrainGuid && inputs_.contribution == target) {
        return;
    }

    inputs_.contributionTerrain = terrainGuid;
    inputs_.contribution = target;
    ++inputs_.contributionRevision;
    ++inputs_.stateRevision;
}

void TerrainWorldDisplay::LayerColorsChanged() noexcept {
    ++inputs_.colorRevision;
}

bool TerrainWorldDisplay::WantsDisplay() const noexcept {
    const TerrainViewMode mode = inputs_.viewMode;
    if (inputs_.toolsActive) {
        return mode != TerrainViewMode::Normal || inputs_.tool.showRegion ||
               inputs_.tool.showComponents || inputs_.brushTerrain != Guid{};
    }

    return mode != TerrainViewMode::Normal && !IsEditModeOnly(mode);
}

void TerrainWorldDisplay::Update() noexcept {
    if (!WantsDisplay()) {
        Clear();
        return;
    }

    // 연결이 없으면 기다린다. 있던 표시는 component가 기억하고 있다.
    RenderTerrainScene* scene = world_.GetRenderTerrainScene();
    RenderMaterialScene* materials = world_.GetRenderMaterialScene();
    if (scene == nullptr || materials == nullptr || scene->ConnectionSerial() == 0) {
        return;
    }

    if (!scene_) {
        const uint64 inputRevision = inputs_.stateRevision + inputs_.brushRevision;
        if (failedState_ == inputRevision) {
            return;
        }

        auto made =
            UniquePtr<terrain::TerrainDisplayScene>::TryMake(TerrainAllocator(), world_, colors_);
        if (!made) {
            failedState_ = inputRevision;
            Log::Error(LogTerrainTools, "The terrain editor display could not be made: {Error}",
                       ErrorCodeName(made.Error()));
            return;
        }

        failedState_ = 0;
        scene_ = Move(made.Value());
    }

    scene_->Update(inputs_, *scene, *materials);
}

void TerrainWorldDisplay::Clear() noexcept {
    if (scene_) {
        scene_->Clear();
        scene_ = nullptr;
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
