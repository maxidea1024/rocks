// 지형 편집 모드의 edit layer(Docs/Design/Terrain 8.11.2절): 고른 layer, 목록의 명령.
#include "TerrainEditMode.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../EditLayers/TerrainEditLayerEditing.h"

#include <Core/Move.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>

namespace rocks {

Guid TerrainEditMode::EditLayer() const noexcept {
    return target_->EditLayer();
}

void TerrainEditMode::SetEditLayer(const Guid& layer) noexcept {
    if (layer == EditLayer()) {
        // 고르지 않아 맨 아래 layer를 쓰고 있었을 수도 있다. 이제부터는 차례가 바뀌어도 이 layer다.
        target_->SetEditLayer(layer);
        return;
    }

    FinishPress();
    target_->SetEditLayer(layer);
    RefreshBrush();
    modes_.RequestUpdate();
}

Result<void> TerrainEditMode::MakeEditLayers(const editor::PanelServices& services) noexcept {
    TerrainEditLayerEditing::Queries queries;
    queries.block =
        Delegate<TerrainEditBlock()>::CreateLambda([this]() noexcept { return ModeBlock(); });
    queries.target = Delegate<TerrainToolTargetType()>::CreateLambda(
        [this]() noexcept { return LayerTargetType(); });
    // Start가 열린 레벨을 보았다.
    auto layers = UniquePtr<TerrainEditLayerEditing>::TryMake(allocator_, *target_, *preferences_,
                                                              service_, *services.levels,
                                                              Move(queries), MakeRunnerCalls());
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    editLayers_ = Move(layers.Value());
    return Result<void>::Success();
}

TerrainEditRunner::Calls TerrainEditMode::MakeRunnerCalls() noexcept {
    TerrainEditRunner::Calls calls;
    calls.begin = Delegate<TerrainEditBlock()>::CreateLambda([this]() noexcept {
        FinishPress();
        // undo가 남긴 병합을 먼저 한다. 대상이 바뀔 수 있다.
        RefreshStale();
        return ModeBlock();
    });
    calls.end = Delegate<void()>::CreateLambda([this]() noexcept {
        RefreshBrush();
        modes_.RequestUpdate();
    });
    return calls;
}

bool TerrainEditMode::IsDraggingLayerAlpha() const noexcept {
    return editLayers_ != nullptr && editLayers_->IsDraggingAlpha();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
