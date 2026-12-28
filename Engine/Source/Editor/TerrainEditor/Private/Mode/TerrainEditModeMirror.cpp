// 지형 편집 모드의 Mirror 도구: 적용과 선의 자리(Docs/Design/Terrain 8.9.7절).
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTransaction.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainTools/World/TerrainMirrorOps.h>

namespace rocks {

namespace {

// 레벨의 undo 메뉴에 보이는 이름이다.
constexpr StringView MirrorApplyTitle("Terrain Editing: Mirror Terrain");
// 도구 설정의 undo 메뉴에 보이는 이름이다.
constexpr StringView MirrorCenterTitle("Center Mirror Point");

} // namespace

// --- 선의 자리

Optional<Vec2d> TerrainEditMode::MirrorPoint() const noexcept {
    auto borrow = document_->Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    if (!settings) {
        Log::Error(LogTerrainEditor, "The terrain tool settings could not be read: {Error}",
                   ErrorCodeName(settings.Error()));
        return {};
    }

    return settings.Value()->mirrorPoint;
}

void TerrainEditMode::PlaceMirrorPoint() noexcept {
    // 다른 도구에서는 정하지 않은 값으로 돌려 둔다. Mirror를 켤 때 지형 가운데가 된다.
    const Optional<Vec2d> center =
        kind_ == TerrainToolKind::Mirror ? mirror_->Center() : Optional<Vec2d>();
    if (auto placed = document_->PlaceMirrorPoint(center ? *center : Vec2d()); !placed) {
        Log::Warning(LogTerrainEditor, "The mirror point could not be centered: {Error}",
                     ErrorCodeName(placed.Error()));
    }
}

void TerrainEditMode::RecenterMirror() noexcept {
    if (kind_ != TerrainToolKind::Mirror || !modes_.CanEdit() || mirror_->IsDragging()) {
        return;
    }

    // 실패는 문서가 로그로 남긴다.
    if (const Optional<Vec2d> center = mirror_->Center()) {
        (void)document_->SetMirrorPoint(*center, MirrorCenterTitle);
    }
}

// --- 적용

TerrainEditBlock TerrainEditMode::MirrorBlock() const noexcept {
    const TerrainEditBlock block = Block();
    if (block != TerrainEditBlock::None) {
        return block;
    }

    const TerrainEditBlock layer = LayerBlock();
    if (layer != TerrainEditBlock::None) {
        return layer;
    }

    return mirror_->HasLine() ? TerrainEditBlock::None : TerrainEditBlock::NoMirrorLine;
}

bool TerrainEditMode::CanApplyMirror() const noexcept {
    return kind_ == TerrainToolKind::Mirror && modes_.CanEdit() && mirror_->HasLine();
}

void TerrainEditMode::ApplyMirror(const ui::Element& from) noexcept {
    FinishPress();
    // 남은 병합을 먼저 한다. 대상이 사라졌으면 도구가 바뀐다.
    RefreshStale();
    if (kind_ != TerrainToolKind::Mirror || !modes_.CanEdit() || mirror_->IsDragging()) {
        return;
    }

    if (const TerrainEditBlock block = MirrorBlock(); block != TerrainEditBlock::None) {
        prompter_->ShowBlocked(from, services_->shaper, block);
        return;
    }

    const Optional<TerrainToolPreferences::Values> values = ReadValues();
    const Optional<Vec2d> point = values ? MirrorPoint() : Optional<Vec2d>();
    if (!point) {
        return;
    }

    TerrainToolTransaction transaction(*target_, MirrorApplyTitle);
    const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        auto changed = MirrorTerrain(target_->GetWorld(), target_->TerrainGuid(),
                                     target_->EditLayer(), values->mirror, *point, sink);
        return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
    };
    if (auto applied = transaction.Run(TerrainToolTransaction::Edit::CreateLambda(edit));
        !applied) {
        // 다른 편집에 막혀 열지 못한 것은 Transaction이 이미 알렸다.
        if (transaction.IsOpen() || applied.Error() != ErrorCode::Busy) {
            Log::Error(LogTerrainEditor, "\"{Title}\" failed and was undone: {Error}",
                       MirrorApplyTitle, ErrorCodeName(applied.Error()));
        }

        transaction.Cancel();
        return;
    }

    transaction.Close();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
