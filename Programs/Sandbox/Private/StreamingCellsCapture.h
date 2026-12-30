#pragma once

#include "StreamingCellsView.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Gameplay/GameInstanceClient.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

namespace sandbox {

// 플레이어를 그 자리에 두고 스트리밍 셀을 내리거나, 내렸다가 다시 올린다(Docs/Design/Ignis
// 14.17.9절). 시점이 그대로라 셀을 건드리지 않은 화면과 견줄 수 있다. 플레이어의 스트리밍 소스를
// 끄고 켜서 움직이며, 단계는 프레임 수가 아니라 셀 상태로 넘어간다. 단계마다 셀 수를 로그로
// 남긴다.
//
// 사용 예(장면이 준비된 뒤 프레임마다):
//   StreamingCellsCapture cells(allocator, StreamingCellsView::Reloaded);
//   auto ready = cells.Update(client, screen.IsSceneLoading(world));
//   if (!ready) { engine.RequestExit(); }
//   else if (ready.Value()) { captureFrame = frame + settleFrames; }
//
// 게임 스레드 전용이다.
class StreamingCellsCapture {
public:
    StreamingCellsCapture(rocks::Allocator& allocator, StreamingCellsView view) noexcept
        : view_(view), cells_(allocator) {
    }

    // 다음 단계로 넘어갈 수 있으면 넘어간다. isLoading은 앞 프레임이 그린 장면에 아직 기다리는 것이
    // 있는지다. 돌려주는 값은 셀이 view의 상태에 이르렀는지다. 이른 뒤에는 늘 참이다.
    //
    // 오류(Error 로그): 스트리밍하는 World가 없거나 올라온 셀이 없음 NotReady, 셀의 준비나 편입이
    // 실패함(그 오류), World 접근 오류, 할당 실패.
    rocks::Result<bool> Update(rocks::GameInstanceClient& client, bool isLoading) noexcept;

    // 상한 프레임까지 끝나지 않았을 때 무엇을 기다리고 있었는지 Error로 남긴다.
    void ReportUnfinished() const noexcept;

private:
    enum class Step : rocks::uint8 {
        Start,
        Unloading,
        Empty,
        Loading,
        Done
    };

    // 처음에 올라와 있던 공간 셀이다. 층 셀은 소스를 꺼도 내려가지 않아 뺀다.
    struct Cell {
        rocks::uint32 index = 0;
        rocks::ObjectHandle level;
    };

    rocks::Result<bool> Advance(rocks::GameInstance& game, bool isLoading) noexcept;
    rocks::Result<void> Begin(rocks::GameInstance& game, rocks::World& world,
                              const rocks::WorldStreamingSubsystem& streaming) noexcept;
    // 적어 둔 셀이 모두 state인지다. 실패한 셀이 있으면 그 오류다.
    rocks::Result<bool> AreCells(const rocks::WorldStreamingSubsystem& streaming,
                                 rocks::StreamingCellState state) noexcept;
    // 처음에 올라와 있던 Level이 World에 남아 있는지다.
    bool HasOldLevels(const rocks::World& world) const noexcept;

    StreamingCellsView view_;
    Step step_ = Step::Start;
    rocks::Array<Cell> cells_;
    // 마지막으로 본 때 아직 바라는 상태가 아니던 셀의 수와 그 첫 셀이다.
    rocks::uint32 waitingCells_ = 0;
    rocks::uint32 firstWaitingCell_ = 0;
    // 셀을 내린 채 그린 프레임 수다.
    rocks::uint32 emptyFrames_ = 0;
    // 셀이 모두 올라오고 장면이 기다리는 것도 없는 프레임이 이어진 수다.
    rocks::uint32 settledFrames_ = 0;
};

} // namespace sandbox
