#pragma once

#include "MountainGrid.h"
#include "MountainOpenSet.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace sandbox::mountain {

// 높이에서 물길을 구한다(Docs/Design/Terrain 14.7.5절 TN5g3). 정점마다 물이 내려가는 이웃 하나와
// 그 정점을 지나는 물이 모인 넓이를 준다. 격자의 가장자리는 모두 바다다: 물은 거기서 끝난다.
//
// 웅덩이는 넘칠 때까지 채운 높이로 길을 정하므로(우선순위 큐 채우기) 어느 정점에서 출발해도 물길이
// 가장자리에 닿는다. 높이 자체는 바꾸지 않는다.
//
// 배열을 다음 Route에 다시 쓴다. 스레드 하나에서만 쓴다.
class MountainFlow {
public:
    explicit MountainFlow(rocks::Allocator& allocator) noexcept;

    // heights(grid.Count()개, m)의 물길을 구한다. 실패는 OutOfMemory뿐이고 그 뒤 결과를 읽지
    // 않는다.
    rocks::Result<void> Route(const MountainGrid& grid, rocks::Span<const float> heights) noexcept;

    // 물이 내려가는 이웃이 자기보다 먼저 오는 정점 순서다.
    rocks::Span<const rocks::int32> Order() const noexcept {
        return order_.View();
    }

    // 물이 내려가는 이웃이다. 가장자리는 NoReceiver다.
    rocks::Span<const rocks::int32> Receivers() const noexcept {
        return receivers_.View();
    }

    // 그 이웃까지의 거리(m)다.
    rocks::Span<const float> Lengths() const noexcept {
        return lengths_.View();
    }

    // 지나는 물이 모인 넓이(m²)다. 자기 칸을 센다.
    rocks::Span<const float> Areas() const noexcept {
        return areas_.View();
    }

    static constexpr rocks::int32 NoReceiver = -1;

private:
    rocks::Result<void> Prepare(const MountainGrid& grid,
                                rocks::Span<const float> heights) noexcept;
    rocks::Result<void> Fill(const MountainGrid& grid) noexcept;
    void ChooseReceivers(const MountainGrid& grid) noexcept;
    void Accumulate() noexcept;

    MountainOpenSet open_;
    // 웅덩이를 채운 높이다.
    rocks::Array<float> filled_;
    rocks::Array<rocks::uint8> visited_;
    rocks::Array<rocks::int32> order_;
    rocks::Array<rocks::int32> receivers_;
    rocks::Array<float> lengths_;
    rocks::Array<float> areas_;
};

} // namespace sandbox::mountain
