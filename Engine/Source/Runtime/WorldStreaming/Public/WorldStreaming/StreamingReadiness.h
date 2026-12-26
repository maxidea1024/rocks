#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <WorldStreaming/WorldStreamingState.h>

namespace rocks {

// 어떤 자리나 월드 층의 셀이 얼마나 준비됐는지다(WorldStreamingSubsystem::QueryStreaming·
// QueryLayer).
//
// 사용 예:
//   const float progress = readiness.cells == 0
//                              ? 1.0f
//                              : static_cast<float>(readiness.reachedCells) / readiness.cells;
struct StreamingReadiness {
    // Running이 아니면 아래 수는 모두 0이다.
    WorldStreamingState state = WorldStreamingState::Idle;
    // 층이나 스트리밍 방식을 바꾼 뒤 아직 셀을 고르지 않았다(QueryLayer). 아래 수는 모두 0이다.
    bool selecting = false;
    // 바라는 셀과 그 가운데 바라는 상태에 이른 셀이다. 위치와 무관한 셀도 든다.
    uint32 cells = 0;
    uint32 reachedCells = 0;
    // 그 자리의 셀 가운데 준비나 편입에 실패한 것이다. 소스가 셀을 놓았다가 다시 바라기 전에는
    // 다시 읽지 않으므로 기다려도 이르지 못한다. error는 올릴 순서로 처음 실패한
    // 셀의 오류다.
    uint32 failedCells = 0;
    ErrorCode error = ErrorCode::None;
    // 실패한 셀 가운데 위치와 무관한 것이다(이 자리의 문제가 아니다).
    uint32 failedCommonCells = 0;

    // 모두 이르렀거나 스트리밍하는 맵이 없다.
    bool IsCompleted() const noexcept {
        return state == WorldStreamingState::Idle ||
               (state == WorldStreamingState::Running && !selecting && reachedCells == cells);
    }

    // 아직 준비하는 셀이 있거나 첫 판정 전이다.
    bool IsWaiting() const noexcept {
        return state == WorldStreamingState::Starting ||
               (state == WorldStreamingState::Running &&
                (selecting || reachedCells + failedCells + failedCommonCells < cells));
    }
};

} // namespace rocks
