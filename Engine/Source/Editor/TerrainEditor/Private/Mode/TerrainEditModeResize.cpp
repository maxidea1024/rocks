// 지형 편집 모드의 Resize 도구(Docs/Design/Terrain 8.9.8절과 9.8.5절): 새 크기와 region 격자의 처음
// 값, 바꿀 수 있는지, 적용.
#include "TerrainEditMode.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainSelectionStep.h"
#include "../Tools/TerrainToolTransaction.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/World/TerrainRegionOps.h>
#include <TerrainTools/World/TerrainResize.h>
#include <TerrainTools/World/TerrainResizeOps.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks {

namespace {

// 레벨의 undo 메뉴에 보이는 이름이다(UE).
constexpr StringView ResizeTitle("Changing Terrain Component Size");
constexpr StringView ResizeGridTitle("Change Terrain Region Grid");

} // namespace

bool TerrainEditMode::IsStreamingLevel() const noexcept {
    World& world = target_->GetWorld();
    bool isStreaming = false;
    // 설정이 없는 레벨은 스트리밍을 켜지 않은 것이다.
    (void)world.With<WorldSettings>(
        world.LevelWorldSettings(services_->levels->Level()),
        [&](const WorldSettings& settings) noexcept { isStreaming = settings.streaming.enabled; });
    return isStreaming;
}

Optional<int32> TerrainEditMode::CurrentGridSize() const noexcept {
    const TerrainInfo* info = target_->Info();
    Optional<int32> size;
    if (info != nullptr) {
        // 주인이 없으면 비어 있다.
        (void)target_->GetWorld().With<Terrain>(info->Owner(), [&](const Terrain& owner) noexcept {
            size = owner.gridSizeInComponents;
        });
    }

    return size;
}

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

    const Optional<int32> gridSize = CurrentGridSize();
    if (auto placed = document_->PlaceResize(current->subsectionSizeQuads, current->numSubsections,
                                             gridSize ? *gridSize : 0);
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

    // component 크기가 같아도 region 격자는 바꿀 수 있다.
    const Optional<int32> gridSize = CurrentGridSize();
    return refusal.Value() == TerrainResizeRefusal::SameSize && gridSize &&
                   *gridSize != resize->gridSizeInComponents
               ? TerrainResizeRefusal::None
               : refusal.Value();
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
    const Optional<TerrainSizing> current = CurrentSizing();
    const bool isGridOnly = current &&
                            current->subsectionSizeQuads == resize->subsectionSizeQuads &&
                            current->numSubsections == resize->numSubsections;
    const StringView title = isGridOnly ? ResizeGridTitle : ResizeTitle;
    ObjectHandle terrain{};
    TerrainToolTransaction transaction(*target_, title);
    const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        auto resized = ResizeTerrain(target_->GetWorld(), target_->TerrainGuid(), *resize, sink);
        if (!resized) {
            return Result<void>::Failure(resized.Error());
        }

        terrain = resized.Value();
        return Result<void>::Success();
    };
    auto applied = isGridOnly ? RunGridChange(transaction, resize->gridSizeInComponents)
                              : transaction.Run(TerrainToolTransaction::Edit::CreateLambda(edit));
    if (!applied) {
        // 다른 편집에 막혀 열지 못한 것은 Transaction이 이미 알렸다.
        if (transaction.IsOpen() || applied.Error() != ErrorCode::Busy) {
            Log::Error(LogTerrainEditor, "\"{Title}\" failed and was undone: {Error}", title,
                       ErrorCodeName(applied.Error()));
        }

        transaction.Cancel();
        resizeFailed_ = true;
        return;
    }

    transaction.Close();
    if (isGridOnly) {
        // 지형은 그대로다. 고른 component의 handle이 바뀌었다.
        ShowPicked(false);
        return;
    }

    // 새 지형을 고르고 대상으로 삼는다. 도구는 그대로고, 새 값은 새 지형의 크기에서 시작한다.
    SelectOnly(terrain);
    RefreshTarget();
}

Result<void> TerrainEditMode::RunGridChange(TerrainToolTransaction& transaction,
                                            int32 gridSize) noexcept {
    // 격자를 바꾸면 component가 모두 새 객체가 된다. 앞의 선택은 바꾸기 전에, 뒤의 선택은 바꾼 뒤에
    // 기록한다. 그래야 undo와 redo의 적용 때 고를 component가 살아 있다.
    const auto readSelected = [this](Array<ObjectHandle>& out) noexcept {
        const TerrainSelection* selection = target_->Selection();
        return selection != nullptr ? selection->SelectedComponents(out) : Result<void>::Success();
    };
    const auto record = [this](Span<const ObjectHandle> before,
                               Span<const ObjectHandle> after) noexcept {
        return before.IsEmpty() && after.IsEmpty()
                   ? Result<void>::Success()
                   : TerrainSelectionStep::Record(target_->History(), target_->GetWorld(),
                                                  target_->TerrainGuid(), before, after);
    };
    return transaction.Run(TerrainToolTransaction::Edit::CreateLambda(
        [&](TerrainChangeSink& sink) noexcept -> Result<void> {
            Array<ObjectHandle> selected(TerrainAllocator());
            auto done = readSelected(selected);
            if (done) {
                done = record(selected.View(), {});
            }

            if (done) {
                auto changed = ChangeTerrainGridSize(target_->GetWorld(), target_->TerrainGuid(),
                                                     gridSize, sink);
                done = changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
            }

            if (done) {
                done = readSelected(selected);
            }

            return done ? record({}, selected.View()) : Move(done);
        }));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
