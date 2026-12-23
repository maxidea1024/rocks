// 지형 편집 모드의 Resize 도구(Docs/Design/Terrain 8.9.8절): 새 크기의 처음 값, 바꿀 수 있는지,
// 적용.
#include "TerrainEditMode.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTransaction.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/World/TerrainResize.h>
#include <TerrainTools/World/TerrainResizeOps.h>
#include <World/World.h>

namespace rocks {

namespace {

// 레벨의 undo 메뉴에 보이는 이름이다(UE).
constexpr StringView ResizeTitle("Changing Terrain Component Size");

} // namespace

Optional<TerrainSizing> TerrainEditMode::CurrentSizing() const noexcept {
    const TerrainInfo* info = target_->Info();
    return info != nullptr ? Optional<TerrainSizing>(CurrentTerrainSizing(*info))
                           : Optional<TerrainSizing>();
}

void TerrainEditMode::PlaceResize() noexcept {
    resizeFailed_ = false;
    const Optional<TerrainSizing> current = CurrentSizing();
    if (!current || current->componentCountX == 0) {
        return;
    }

    if (auto placed =
            document_->PlaceResizeSections(current->subsectionSizeQuads, current->numSubsections);
        !placed) {
        Log::Warning(LogTerrainEditor,
                     "The new component size could not start at the size of the terrain: {Error}",
                     ErrorCodeName(placed.Error()));
    }
}

Optional<TerrainResize> TerrainEditMode::WantedResize() const noexcept {
    auto borrow = document_->Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    if (!settings) {
        Log::Error(LogTerrainEditor, "The terrain tool settings could not be read: {Error}",
                   ErrorCodeName(settings.Error()));
        return {};
    }

    return settings.Value()->Resize();
}

TerrainResizeRefusal TerrainEditMode::ResizeRefusal() const noexcept {
    const Optional<TerrainResize> resize = WantedResize();
    if (!resize || target_->Info() == nullptr) {
        return TerrainResizeRefusal::Empty;
    }

    const Result<TerrainResizeRefusal> refusal =
        CheckTerrainResize(target_->GetWorld(), target_->TerrainGuid(), *resize);
    if (!refusal) {
        Log::Warning(LogTerrainEditor,
                     "The new component size of the terrain could not be checked: {Error}",
                     ErrorCodeName(refusal.Error()));
        return TerrainResizeRefusal::Empty;
    }

    return refusal.Value();
}

bool TerrainEditMode::CanApplyResize() const noexcept {
    return kind_ == TerrainToolKind::Resize && modes_.CanEdit() && !document_->History().IsOpen() &&
           Block() == TerrainEditBlock::None && ResizeRefusal() == TerrainResizeRefusal::None;
}

void TerrainEditMode::ApplyResize() noexcept {
    FinishPress();
    // 남은 병합을 먼저 한다. 대상이 사라졌으면 도구가 바뀐다.
    RefreshStale();
    const Optional<TerrainResize> resize =
        CanApplyResize() ? WantedResize() : Optional<TerrainResize>();
    if (!resize) {
        return;
    }

    resizeFailed_ = false;
    modes_.RequestUpdate();
    ObjectHandle terrain{};
    TerrainToolTransaction transaction(*target_, ResizeTitle);
    const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        auto resized = ResizeTerrain(target_->GetWorld(), target_->TerrainGuid(), *resize, sink);
        if (!resized) {
            return Result<void>::Failure(resized.Error());
        }

        terrain = resized.Value();
        return Result<void>::Success();
    };
    if (auto applied = transaction.Run(TerrainToolTransaction::Edit::CreateLambda(edit));
        !applied) {
        // 다른 편집에 막혀 열지 못한 것은 Transaction이 이미 알렸다.
        if (transaction.IsOpen() || applied.Error() != ErrorCode::Busy) {
            Log::Error(LogTerrainEditor, "\"{Title}\" failed and was undone: {Error}", ResizeTitle,
                       ErrorCodeName(applied.Error()));
        }

        transaction.Cancel();
        resizeFailed_ = true;
        return;
    }

    transaction.Close();
    // 새 지형을 고르고 대상으로 삼는다. 도구는 그대로고, 새 값은 새 지형의 크기에서 시작한다.
    SelectOnly(terrain);
    RefreshTarget();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
