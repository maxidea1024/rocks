#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Base/NumericLimits.h>
#include <Core/Result.h>
#include <World/Streaming/StreamingSource.h>
#include <WorldStreaming/StreamingCellIndex.h>
#include <WorldStreaming/StreamingCellTarget.h>

namespace rocks {

// 소스와의 거리를 재지 않은 셀의 비율이다.
inline constexpr double NoStreamingRatio = NumericLimits<double>::Max();

// 이번 판정이 셀 하나에 바라는 것이다(Docs/Design/WorldStreaming 4.4.2·4.5절).
struct StreamingCellDemand {
    StreamingCellTarget target = StreamingCellTarget::Unloaded;
    // 셀을 고른 소스 priority의 최솟값이다.
    uint8 sourcePriority = StreamingSourcePriority::Lowest;
    // 고른 범위에 대한 거리와 방향 값의 최솟값이다. 0(범위의 가운데·앞쪽)부터 1까지이고 작을수록
    // 먼저다.
    double spatialOrder = 1.0;
    // 소스에서 셀 내용까지의 거리를 고른 범위의 반지름으로 나눈 값의 최솟값이다. blockingRatio는
    // blockOnSlowLoading인 소스만 본다. 거리로 고르지 않은 셀은 NoStreamingRatio다.
    double ratio = NoStreamingRatio;
    double blockingRatio = NoStreamingRatio;
};

// 스트리밍 소스가 고른 셀과 그 순서다(UE FWorldPartitionStreamingPolicy의 판정 결과). 같은 객체를
// 다시 쓰면 메모리를 다시 쓴다. 같은 입력에 늘 같은 결과를 낸다(소스 순서는 무관).
class ROCKS_WORLDSTREAMING_API StreamingCellSelection {
public:
    explicit StreamingCellSelection(Allocator& allocator) noexcept;

    // index의 모든 셀을 판정한다. layerTargets는 셀마다 층 상태가 허락하는 상태다
    // (StreamingCellLayerTarget). 여러 소스가 고른 셀은 가장 높은 상태가 되고, 위치와 무관한 셀은
    // 소스가 없어도 층 상태만큼 바란다. sources는 모두 IsUsableStreamingSource여야 한다.
    //
    // 오류: layerTargets의 크기가 셀 수와 다르면 InvalidArgument, 할당 실패. 실패하면 결과는 빈다.
    //
    // 사용 예:
    //   if (auto selected = selection.Select(index, sources.View(), layerTargets.View())) {
    //       for (uint32 cell : selection.Order()) { ... selection.Demands()[cell].target ... }
    //   }
    Result<void> Select(const StreamingCellIndex& index, Span<const StreamingSource> sources,
                        Span<const StreamingCellTarget> layerTargets) noexcept;

    // 소스와 무관하게 모든 셀을 층 상태만큼 바란다. 전용 서버의
    // 방식(WorldStreamingMode::AllCellsWithoutClientOnly)이 쓴다. 순서는 위치와 무관한 셀을 고를
    // 때와 같다. 오류는 Select와 같다.
    Result<void> SelectAll(const StreamingCellIndex& index,
                           Span<const StreamingCellTarget> layerTargets) noexcept;

    // 셀 번호마다 바라는 것이다.
    Span<const StreamingCellDemand> Demands() const noexcept {
        return demands_.View();
    }

    // Unloaded가 아닌 셀의 번호를 올릴 순서로 늘어놓은 것이다. Activated를 바라는 셀이 모두
    // Loaded를 바라는 셀보다 앞이고, 그 안에서는 소스 priority → 높은 단계 → 셀 priority →
    // spatialOrder → 셀 번호 순이다.
    Span<const uint32> Order() const noexcept {
        return order_.View();
    }

    void Clear() noexcept;

private:
    Result<void> Run(const StreamingCellIndex& index, Span<const StreamingSource> sources,
                     Span<const StreamingCellTarget> layerTargets) noexcept;
    Result<void> AddSource(const StreamingCellIndex& index, const StreamingSource& source,
                           Span<const StreamingCellTarget> layerTargets) noexcept;
    Result<void> SortOrder(const StreamingCellIndex& index) noexcept;

    Array<StreamingCellDemand> demands_;
    Array<uint32> order_;
    // 범위 하나가 고른 셀을 받는 자리다.
    Array<uint32> found_;
};

} // namespace rocks
