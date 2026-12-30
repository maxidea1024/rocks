#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 창(호스트) 하나가 프레임마다 내는 값의 종류다(Docs/Design/UiToolkit 53.10.4절).
enum class UiStatistic : uint8 {
    // 앞에 그린 프레임 뒤 들어온 무효화 호출 수다(이유별 — InvalidationReason과 같은 순서).
    InvalidationsLayout,
    InvalidationsArrangement,
    InvalidationsPaint,
    InvalidationsPaintPlan,
    InvalidationsVolatility,
    // 창 그리기 캐시가 이 프레임에 다시 기록한 요소(배경·전경) 수와, 기록 순서를 처음부터 다시
    // 만들었는지(0·1)다.
    PaintCalls,
    PaintOverlayCalls,
    PaintRebuilds,
    // 다시 만들면서 옮겨 쓴 CachePanel 가지와 그 항목 수다.
    PaintReusedBranches,
    PaintReusedEntries,
    // 가진 렌더 타깃 수와 이 프레임에 다시 그린 보관 표면 수다.
    RetainedTargets,
    RetainedCaptures,
    // 트리에 붙은 가상 목록 행 수다.
    ListRows,
    // 창 그리기 묶음의 명령·정점 수다.
    BatchCommands,
    BatchVertices,
    // clip이 있는 명령 수와 stencil로 자르는 회전 clip zone 수다.
    ClipCommands,
    ClipZones,
    Count,
};

inline constexpr usize UiStatisticCount = static_cast<usize>(UiStatistic::Count);

// 프레임에 한 일의 수인지다. 거짓이면 지금 가진 수(타깃·행·묶음)다. 그리지 않은 프레임에는 일의
// 수만 0이 된다.
ROCKS_UIFRAMEWORK_API bool IsPerFrame(UiStatistic statistic) noexcept;

// 창(호스트) 하나의 마지막 프레임 값이다.
//
// 사용 예:
//   const uint64 calls = window.Statistics().Get(UiStatistic::PaintCalls);
struct UiFrameStatistics {
    uint64 values[UiStatisticCount]{};

    uint64 Get(UiStatistic statistic) const noexcept {
        return values[static_cast<usize>(statistic)];
    }

    void Set(UiStatistic statistic, uint64 value) noexcept {
        values[static_cast<usize>(statistic)] = value;
    }
};

} // namespace rocks::ui
