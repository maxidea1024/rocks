#include "StreamingCellsCapture.h"

#include <Core/Diagnostics/Log.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>

namespace sandbox {

using namespace rocks;

namespace StreamingCellsCapture_cpp {

namespace {

constexpr LogCategory LogStreamingCells{"Sandbox.StreamingCells"};

// 셀을 내린 채 그리는 프레임 수다. 시간 이력에서 셀이 사라질 만큼 길고, 어두운 화면에 자동 노출이
// 크게 따라가지 않을 만큼 짧다.
constexpr uint32 EmptyFrameCount = 30;

// 셀을 올린 프레임에는 아직 장면에 전하지 않아 기다리는 것이 0으로 보인다. 그래서 두 번 이어서
// 본다.
constexpr uint32 SettledFrameCount = 2;

// 로컬 플레이어의 스트리밍 소스를 모두 켜거나 끈다.
Result<void> EnableStreamingSources(GameInstance& game, World& world, bool isEnabled) noexcept {
    for (uint32 index = 0; index < game.LocalPlayerCount(); ++index) {
        ObjectHandle controller;
        auto found =
            game.WithLocalPlayer(game.LocalPlayerAt(index), [&](LocalPlayer& player) noexcept {
                controller = player.PlayerControllerHandle();
            });
        if (!found) {
            return found;
        }

        auto changed =
            world.With<PlayerController>(controller, [&](PlayerController& value) noexcept {
                value.streamingSourceEnabled = isEnabled;
            });
        if (!changed) {
            return changed;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace StreamingCellsCapture_cpp

Result<bool> StreamingCellsCapture::Update(GameInstanceClient& client, bool isLoading) noexcept {
    using namespace StreamingCellsCapture_cpp;
    if (view_ == StreamingCellsView::None || step_ == Step::Done) {
        return Result<bool>::Success(true);
    }

    auto advanced = client.WithInstance(
        [&](GameInstance& game) noexcept -> Result<bool> { return Advance(game, isLoading); });
    if (!advanced) {
        Log::Error(LogStreamingCells,
                   "The streaming cells could not be unloaded or reloaded: {Error}",
                   ErrorCodeName(advanced.Error()));
    }

    return advanced;
}

void StreamingCellsCapture::ReportUnfinished() const noexcept {
    using namespace StreamingCellsCapture_cpp;
    const bool isUnloading = step_ == Step::Start || step_ == Step::Unloading;
    if (waitingCells_ != 0) {
        Log::Error(LogStreamingCells,
                   "{Waiting} of {Count} streaming cells were not {State} in time (first cell "
                   "{Cell})",
                   waitingCells_, cells_.Size(),
                   isUnloading ? StringView("unloaded") : StringView("reloaded"),
                   firstWaitingCell_);
        return;
    }

    Log::Error(LogStreamingCells,
               "The streaming cells changed, but {Reason} was still pending at the last frame",
               isUnloading ? StringView("the removal of their old levels")
                           : StringView("the scene they load"));
}

Result<bool> StreamingCellsCapture::Advance(GameInstance& game, bool isLoading) noexcept {
    using namespace StreamingCellsCapture_cpp;
    World* world = game.CurrentWorld();
    const auto* streaming =
        world != nullptr ? world->GetSubsystem<WorldStreamingSubsystem>() : nullptr;
    if (streaming == nullptr || streaming->State() != WorldStreamingState::Running) {
        Log::Error(LogStreamingCells, "The level does not stream its cells");
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    switch (step_) {
    case Step::Start: {
        if (auto begun = Begin(game, *world, *streaming); !begun) {
            return Result<bool>::Failure(begun.Error());
        }

        step_ = Step::Unloading;
        break;
    }
    case Step::Unloading: {
        auto unloaded = AreCells(*streaming, StreamingCellState::Unloaded);
        if (!unloaded) {
            return unloaded;
        }

        // 셀 상태만으로는 옛 Level이 정리됐는지 알 수 없다.
        if (!unloaded.Value() || HasOldLevels(*world)) {
            break;
        }

        Log::Info(LogStreamingCells, "Unloaded {Count} streaming cells", cells_.Size());
        step_ = view_ == StreamingCellsView::Unloaded ? Step::Done : Step::Empty;
        break;
    }
    case Step::Empty: {
        if (++emptyFrames_ < EmptyFrameCount) {
            break;
        }

        if (auto enabled = EnableStreamingSources(game, *world, true); !enabled) {
            return Result<bool>::Failure(enabled.Error());
        }

        step_ = Step::Loading;
        break;
    }
    case Step::Loading: {
        auto activated = AreCells(*streaming, StreamingCellState::Activated);
        if (!activated) {
            return activated;
        }

        settledFrames_ = activated.Value() && !isLoading ? settledFrames_ + 1 : 0;
        if (settledFrames_ < SettledFrameCount) {
            break;
        }

        Log::Info(LogStreamingCells, "Reloaded {Count} streaming cells", cells_.Size());
        step_ = Step::Done;
        break;
    }
    case Step::Done:
        break;
    }

    return Result<bool>::Success(step_ == Step::Done);
}

Result<void> StreamingCellsCapture::Begin(GameInstance& game, World& world,
                                          const WorldStreamingSubsystem& streaming) noexcept {
    using namespace StreamingCellsCapture_cpp;
    const auto count = static_cast<uint32>(streaming.Cells().Size());
    for (uint32 index = 0; index < count; ++index) {
        if (!streaming.Cells()[index].spatial ||
            streaming.CellState(index) != StreamingCellState::Activated) {
            continue;
        }

        if (auto added = cells_.TryPushBack(Cell{index, streaming.CellLevel(index)}); !added) {
            return added;
        }
    }

    if (cells_.IsEmpty()) {
        Log::Error(LogStreamingCells,
                   "None of the {Count} streaming cells is a loaded spatial cell", count);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Log::Info(LogStreamingCells, "Unloading {Count} of {Total} streaming cells", cells_.Size(),
              count);
    return EnableStreamingSources(game, world, false);
}

Result<bool> StreamingCellsCapture::AreCells(const WorldStreamingSubsystem& streaming,
                                             StreamingCellState state) noexcept {
    using namespace StreamingCellsCapture_cpp;
    waitingCells_ = 0;
    for (const Cell& cell : cells_) {
        const StreamingCellState current = streaming.CellState(cell.index);
        if (current == StreamingCellState::Failed) {
            const ErrorCode error = streaming.CellError(cell.index);
            Log::Error(LogStreamingCells, "Streaming cell {Cell} failed: {Error}", cell.index,
                       ErrorCodeName(error));
            return Result<bool>::Failure(error);
        }

        if (current != state) {
            firstWaitingCell_ = waitingCells_ == 0 ? cell.index : firstWaitingCell_;
            ++waitingCells_;
        }
    }

    return Result<bool>::Success(waitingCells_ == 0);
}

bool StreamingCellsCapture::HasOldLevels(const World& world) const noexcept {
    for (const Cell& cell : cells_) {
        if (world.HasLevel(cell.level)) {
            return true;
        }
    }

    return false;
}

} // namespace sandbox
