#include "D3D12PresentTiming.h"

#include <Graphics/DeviceTypes.h>

namespace rocks::graphics::d3d12 {

uint64 RecordPresentTiming(IDXGISwapChain3& swapChain, PresentTimeline& timeline,
                           uint64 inputTime) noexcept {
    UINT number = 0;
    if (FAILED(swapChain.GetLastPresentCount(&number))) {
        return 0;
    }

    timeline.Presented(number, inputTime);
    DXGI_FRAME_STATISTICS statistics = {};
    LARGE_INTEGER frequency = {};
    // 통계가 끊긴 직후(DISJOINT)와 통계가 없는 창은 실패한다. 다음 present가 다시 묻는다.
    if (FAILED(swapChain.GetFrameStatistics(&statistics)) || statistics.SyncQPCTime.QuadPart <= 0 ||
        !QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0) {
        return 0;
    }

    // SyncQPCTime은 SyncRefreshCount번 화면 갱신의 시각이다. 그 갱신에서 처음 나온 present가
    // 아니면 그 present의 시각이 아니다.
    if (statistics.PresentRefreshCount != statistics.SyncRefreshCount) {
        return 0;
    }

    const uint64 displayed =
        TicksToNanoseconds(static_cast<uint64>(statistics.SyncQPCTime.QuadPart),
                           static_cast<uint64>(frequency.QuadPart));
    return timeline.Displayed(statistics.PresentCount, displayed);
}

} // namespace rocks::graphics::d3d12
