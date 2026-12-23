// 지형 편집 모드의 Paint 탭(Docs/Design/Terrain 8.10.3절): 지금 칠 layer, 탭마다 다른 붓 값, 허용
// 목록 칠하기, 칠 제한이 막는 자리.
#include "TerrainEditMode.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/TerrainPaintLayerEditing.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainAllowListEffect.h"
#include "../Tools/TerrainPaintEffect.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainInfoLayer.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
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
    TerrainPaintLayerEditing::Calls calls{.begin =
                                              Delegate<bool()>::CreateLambda([this]() noexcept {
                                                  FinishPress();
                                                  // undo가 남긴 병합을 먼저 한다. 대상이 바뀔 수
                                                  // 있다.
                                                  RefreshStale();
                                                  return modes_.CanEdit();
                                              }),
                                          .end = Delegate<void()>::CreateLambda([this]() noexcept {
                                              RefreshBrush();
                                              modes_.RequestUpdate();
                                          })};
    auto layers = UniquePtr<TerrainPaintLayerEditing>::TryMake(
        allocator_, *target_, *document_, *preferences_, service_, services.assets, services.levels,
        Move(calls));
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    layers_ = Move(layers.Value());
    return Result<void>::Success();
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
