// 지형 편집 모드의 Paint 탭(Docs/Design/Terrain 8.10.3절): 지금 칠 layer, 탭마다 다른 붓 값, 허용
// 목록 칠하기, 칠 제한이 막는 자리.
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/TerrainLayerList.h"
#include "../Layers/TerrainNewLayerEditing.h"
#include "../Layers/TerrainPaintLayerEditing.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainAllowListEffect.h"
#include "../Tools/TerrainPaintEffect.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Render/TerrainViewMode.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainSettings.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainInfoLayer.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TerrainTools/World/TerrainHoleStroke.h>
#include <TerrainTools/World/TerrainPaintRestriction.h>
#include <TerrainTools/World/TerrainPaintRules.h>
#include <World/World.h>

namespace rocks {

// --- 지금 칠 layer

TerrainEditBlock TerrainEditMode::PaintLayerBlock() const noexcept {
    if (!TerrainPaintToolOf(kind_)) {
        return TerrainEditBlock::None;
    }

    const TerrainInfoLayer* layer = target_->PaintLayer();
    if (layer == nullptr) {
        return TerrainEditBlock::NoPaintLayer;
    }

    return layer->layerInfo.IsNull() ? TerrainEditBlock::NoLayerInfo : TerrainEditBlock::None;
}

Name TerrainEditMode::PaintLayer() const noexcept {
    const TerrainInfoLayer* layer = target_->PaintLayer();
    return layer != nullptr ? layer->layerName : Name{};
}

void TerrainEditMode::SetPaintLayer(Name layerName) noexcept {
    if (layerName == PaintLayer()) {
        // 고르지 않아 첫 layer를 쓰고 있었을 수도 있다. 이제부터는 목록의 차례가 바뀌어도 이
        // layer다.
        target_->SetPaintLayer(layerName);
        return;
    }

    FinishPress();
    target_->SetPaintLayer(layerName);
    RefreshBrush();
    modes_.RequestUpdate();
}

Result<void> TerrainEditMode::MakePaintLayers(const editor::PanelServices& services) noexcept {
    auto layers = UniquePtr<TerrainPaintLayerEditing>::TryMake(
        allocator_, *target_, *document_, *preferences_, service_, services.assets, services.levels,
        MakeRunnerCalls());
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    auto list = UniquePtr<TerrainLayerList>::TryMake(allocator_, *target_, service_,
                                                     layers.Value()->MaterialLayers());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    auto newLayers = UniquePtr<TerrainNewLayerEditing>::TryMake(
        allocator_, *target_, *document_, *preferences_, service_, services.assets, *layers.Value(),
        Delegate<void()>::CreateLambda([this]() noexcept {
            // 새 명령의 까닭이 앞에 만들지 못한 까닭에 가려지지 않는다.
            newNotice_ = {};
            RefreshLayerFiles();
            modes_.RequestUpdate();
        }));
    if (!newLayers) {
        return Result<void>::Failure(newLayers.Error());
    }

    layers_ = Move(layers.Value());
    newLayers_ = Move(newLayers.Value());
    layerList_ = Move(list.Value());
    return Result<void>::Success();
}

TerrainLayerAction
TerrainEditMode::LayerAction(Name layer,
                             const editor::EditorViewportModifiers& held) const noexcept {
    using Action = TerrainLayerAction;
    if (!AcceptsControl(held.control)) {
        return Action::None;
    }

    const Action shifted = held.shift ? Action::Inverse : Action::Regular;
    const Optional<TerrainPaintTool> paint = TerrainPaintToolOf(kind_);
    if (!paint) {
        if (!layer.IsNone() || ToolMode() != TerrainToolMode::Sculpt || IsTerrainMaskTool(kind_)) {
            return Action::None;
        }

        // 나머지 도구는 Shift가 방향을 바꾸지 않는다.
        return kind_ == TerrainToolKind::Sculpt || kind_ == TerrainToolKind::Visibility
                   ? shifted
                   : Action::Regular;
    }

    if (layer.IsNone()) {
        return Action::None;
    }

    if (layer == PaintLayer()) {
        return *paint == TerrainPaintTool::Paint ? shifted : Action::Regular;
    }

    // 하나만 칠하는 방식이면 같은 섞기 묶음의 나머지가 줄어든다.
    const TerrainLayerEntry* painted = layerList_->Find(PaintLayer());
    const TerrainLayerEntry* peer = layerList_->Find(layer);
    const Optional<TerrainToolPreferences::Values> values =
        *paint == TerrainPaintTool::Paint && !held.shift && painted != nullptr && peer != nullptr &&
                peer->BlendsWith(*painted)
            ? ReadValues()
            : Optional<TerrainToolPreferences::Values>();
    return values && values->paint.IsExclusive(held.control) ? Action::Inverse : Action::None;
}

TerrainWorldDisplay* TerrainEditMode::Display() const noexcept {
    return target_->Display();
}

DerivedAssetRecipes* TerrainEditMode::DerivedRecipes() const noexcept {
    const auto* loader = target_->GetWorld().GetSubsystem<ComponentAssetLoader>();
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    return manager != nullptr ? manager->DerivedRecipes() : nullptr;
}

bool TerrainEditMode::ShowsLayerPreviews() const noexcept {
    const TerrainSettings* project = preferences_->ProjectSettings();
    if (project != nullptr && !project->displayTargetLayerThumbnails) {
        return false;
    }

    const TerrainWorldDisplay* display = Display();
    return display == nullptr || display->ViewMode() != TerrainViewMode::LayerUsage;
}

void TerrainEditMode::SetLayerDebugChannel(Name layer, uint8 channel) noexcept {
    TerrainWorldDisplay* display = Display();
    if (display == nullptr) {
        return;
    }

    // 표시가 목록을 고치므로 먼저 옮긴다. 지금 목록에 없는 layer도 색을 놓는다: undo로 돌아오면
    // 한 색에 둘이 된다.
    using Channels = TerrainWorldDisplay::LayerChannels;
    Array<Channels> changes(allocator_);
    auto set =
        changes.TryPushBack({.terrain = TerrainGuid(), .layerName = layer, .channels = channel});
    for (const Channels& shown : display->CurrentInputs().debugChannels) {
        const bool isPeer = shown.terrain == TerrainGuid() && shown.layerName != layer;
        if (set && isPeer && (shown.channels & channel) != 0) {
            set = changes.TryPushBack({.terrain = shown.terrain,
                                       .layerName = shown.layerName,
                                       .channels = static_cast<uint8>(shown.channels & ~channel)});
        }
    }

    for (const Channels& change : changes) {
        if (set) {
            set = display->SetLayerDebugChannels(change.terrain, change.layerName, change.channels);
        }
    }

    if (!set) {
        Log::Error(LogTerrainEditor, "The debug color of a terrain layer could not be set: {Error}",
                   ErrorCodeName(set.Error()));
    }

    modes_.RequestUpdate();
}

bool TerrainEditMode::HasPaintLayerLimit() const noexcept {
    const TerrainInfo* info = target_->Info();
    if (info == nullptr || info->Owner().IsNull()) {
        return true; // 알 수 없다
    }

    const auto limit =
        target_->GetWorld().With<TerrainProxy>(info->Owner(), [](TerrainProxy& proxy) noexcept {
            return static_cast<int32>(proxy.maxPaintedLayersPerComponent);
        });
    return !limit || limit.Value() > 0;
}

// --- 붓 값

TerrainSculptValues
TerrainEditMode::ToolValues(const TerrainToolPreferences::Values& values) const noexcept {
    return ToolMode() == TerrainToolMode::Paint ? values.paint.BrushValues(values.sculpt)
                                                : values.sculpt;
}

void TerrainEditMode::SetBrushValues(const TerrainToolPreferences::Values& now,
                                     const TerrainSculptValues& next, StringView title) noexcept {
    if (ToolMode() != TerrainToolMode::Paint) {
        SetSculptValues(now, next, title);
        return;
    }

    TerrainPaintValues paint = now.paint;
    paint.strength = next.strength;
    paint.brushRadius = next.brushRadius;
    paint.brushFalloff = next.brushFalloff;
    if (!(paint == now.paint) && document_->SetPaint(paint, title)) {
        RefreshBrush();
    }
}

// --- 허용 목록 칠하기

bool TerrainEditMode::EditsAllowList(const TerrainToolPreferences::Values& values) const noexcept {
    return kind_ == TerrainToolKind::Paint && (addsAllowed_ || removesAllowed_) &&
           values.paint.restriction == TerrainPaintingRestriction::AllowList;
}

bool TerrainEditMode::NoteAllowKey(const editor::EditorViewportKey& key) noexcept {
    const bool isAdd = key.key == input::Key::Equals;
    if (!isAdd && key.key != input::Key::Minus) {
        return false;
    }

    // 놓은 것은 도구나 설정이 바뀌었어도 적는다.
    bool& held = isAdd ? addsAllowed_ : removesAllowed_;
    if (!key.down) {
        const bool wasHeld = held;
        held = false;
        if (wasHeld) {
            RefreshBrush();
        }

        return wasHeld;
    }

    const Optional<TerrainToolPreferences::Values> values =
        kind_ == TerrainToolKind::Paint && modes_.CanEdit() && !key.modifiers.control &&
                !key.modifiers.alt
            ? ReadValues()
            : Optional<TerrainToolPreferences::Values>();
    if (!values || values->paint.restriction != TerrainPaintingRestriction::AllowList) {
        return false;
    }

    held = true;
    RefreshBrush();
    return true;
}

// --- 누름 하나

Result<UniquePtr<TerrainBrushEffect>>
TerrainEditMode::MakePaintEffect(TerrainPaintTool tool,
                                 const TerrainToolPreferences::Values& values) noexcept {
    using Made = Result<UniquePtr<TerrainBrushEffect>>;
    const TerrainInfoLayer* layer = target_->PaintLayer();
    if (layer == nullptr) {
        return Made::Failure(ErrorCode::NotFound);
    }

    const AssetId layerInfo = layer->layerInfo;
    if (EditsAllowList(values)) {
        // 둘 다 누르면 더한다(UE).
        auto effect = UniquePtr<TerrainAllowListEffect>::TryMake(allocator_, *target_, layerInfo,
                                                                 addsAllowed_);
        return effect ? Made::Success(UniquePtr<TerrainBrushEffect>(Move(effect.Value())))
                      : Made::Failure(effect.Error());
    }

    auto effect = UniquePtr<TerrainPaintEffect>::TryMake(allocator_, *target_, tool, layerInfo,
                                                         preferences_->PaintRules());
    if (!effect) {
        return Made::Failure(effect.Error());
    }

    if (auto collected = effect.Value()->CollectPeers(service_.PaintLayers()); !collected) {
        return Made::Failure(collected.Error());
    }

    return Made::Success(UniquePtr<TerrainBrushEffect>(Move(effect.Value())));
}

// --- 칠 제한이 막는 자리

Result<void> TerrainEditMode::KeepPaintable(const TerrainToolPreferences::Values& values,
                                            Array<ObjectHandle>& components) const noexcept {
    const bool isHole = kind_ == TerrainToolKind::Visibility;
    if ((!isHole && !TerrainPaintToolOf(kind_)) || EditsAllowList(values)) {
        return Result<void>::Success();
    }

    const TerrainInfoLayer* layer = target_->PaintLayer();
    if (!isHole && layer == nullptr) {
        return Result<void>::Success(); // 까닭은 Block()이 알린다
    }

    return KeepTerrainPaintable(target_->GetWorld(), target_->EditLayer(),
                                isHole ? EngineTerrainHoleLayerId : layer->layerInfo,
                                values.paint.restriction, components);
}

Result<bool>
TerrainEditMode::HasPaintable(const TerrainToolHit& hit,
                              const TerrainToolPreferences::Values& values) const noexcept {
    using Found = Result<bool>;
    if (values.paint.restriction == TerrainPaintingRestriction::None) {
        return Found::Success(true);
    }

    // 붓이 덮는 component를 찾는 식은 모든 붓이 같다. 무엇을 고치는지는 보지 않는다.
    const TerrainHoleStroke stroke(target_->TerrainGuid(), target_->EditLayer());
    const TerrainBrushPosition position{.position = hit.position};
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto found =
            stroke.FindComponents(target_->GetWorld(), ToolValues(values), MakeBrush(values),
                                  Span<const TerrainBrushPosition>(&position, 1), components);
        !found) {
        return Found::Failure(found.Error());
    }

    const bool hasAny = !components.IsEmpty();
    if (auto kept = KeepPaintable(values, components); !kept) {
        return Found::Failure(kept.Error());
    }

    return Found::Success(!hasAny || !components.IsEmpty());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
