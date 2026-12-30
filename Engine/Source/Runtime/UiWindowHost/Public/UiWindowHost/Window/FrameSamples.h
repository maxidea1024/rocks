#pragma once

#include <UiWindowHost/Window/FramePercentiles.h>
#include <UiWindowHost/Window/FrameStats.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

namespace rocks::ui {

// 프레임 하나의 단계별 CPU 시간(ms)이다. 창이 여럿이면 창 단계는 창마다 더한 값이다.
struct FrameSampleRow {
    double stages[FrameStageCount]{};
    // 이번 프레임에 다시 그린(그리기 대상을 낸) 창 수다. 배치·기록을 했어도 바뀐 것이 없어 다시
    // 그리지 않은 창은 세지 않는다.
    uint32 drawnWindows = 0;
};

// 예산 측정의 프레임 표본이다(Docs/Design/UiToolkit 50.2절). Reserve로 측정 프레임 수만큼 미리
// 잡고(측정 중 할당 없음) 프레임마다 Add한다. 끝나면 단계·UI CPU 합의 백분위를 낸다. UiWindowSet에
// SetFrameSamples로 달면 Step마다 한 행씩 쌓인다.
//
// 사용 예:
//   FrameSamples samples(allocator);
//   if (auto reserved = samples.Reserve(600); !reserved) { return reserved; }
//   windows.SetFrameSamples(&samples);
//   ... 600번 Step ...
//   const FramePercentiles cpu = samples.UiCpu();
//
// 스레드: 한 스레드(게임 lane)에서만 쓴다. 수명: UiWindowSet에 단 동안 살아 있어야 한다.
class ROCKS_UIWINDOWHOST_API FrameSamples {
public:
    explicit FrameSamples(Allocator& allocator) noexcept;

    // frames 행을 미리 잡고 지금까지의 행을 버린다. 오류: frames 0은 InvalidArgument, 할당 실패.
    Result<void> Reserve(uint32 frames) noexcept;
    // 지금까지의 행을 버리고 잡은 칸(행·백분위 계산용 임시 배열 모두)은 둔다(할당 없음).
    // 데움 프레임이 쌓은 행을 측정 직전에 비울 때 쓴다. 데움 중에 칸이 차면 UiWindowSet은
    // 더 쌓지 않는다. 임시 배열은 Stage·UiCpu가 쓰기 전에 비우므로 여기서 비우지 않는다.
    void Clear() noexcept;
    // 행 하나를 더한다. 오류: Reserve한 수가 찼으면 CapacityExceeded(측정 중 늘리지 않는다).
    Result<void> Add(const FrameSampleRow& row) noexcept;
    usize Count() const noexcept;
    bool IsFull() const noexcept;
    const FrameSampleRow& Row(usize index) const noexcept;
    // stage 시간의 백분위다.
    FramePercentiles Stage(FrameStage stage) noexcept;
    // UI CPU(Input–Submit 합 — SlotWait 제외, 50.2절 "게임 lane")의 백분위다.
    FramePercentiles UiCpu() noexcept;
    // 행마다 UI CPU 합이다.
    static double UiCpuOf(const FrameSampleRow& row) noexcept;

private:
    Array<FrameSampleRow> rows_;
    // 백분위를 낼 때 정렬하는 칸이다(Reserve가 같이 잡는다).
    Array<double> scratch_;
    usize capacity_ = 0;
};

} // namespace rocks::ui
