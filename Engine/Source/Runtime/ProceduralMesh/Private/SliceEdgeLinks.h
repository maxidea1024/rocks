#pragma once

#include "PointGrid.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks::detail {

// 자른 선의 끝점마다 이어질 끝점을 정한다(Docs/Design/DynamicMesh 3.5절 2단계). 끝점 번호는 선
// i의 시작이 2i, 끝이 2i + 1이다.
//
// 같은 자리의 끝점은 매듭 하나다. 매듭에 선이 넷 이상 모이면 각도 차례로 짝을 지어, 이은 줄이 그
// 매듭에서 서로 가로지르지 않는다. 짝은 속이 찬 쐐기 하나를 사이에 둔 두 선이다. 그래서 구멍이 바깥
// 윤곽에 한 점으로 닿으면 한 줄이 되고, 한 점에서 만나는 두 덩어리는 따로 나온다.
//
// 사용 예:
//   SliceEdgeLinks links(endpoints, allocator);
//   if (auto built = links.Build(); !built) { return built; }
//   uint32 next = links.PartnerOf(SliceEdgeLinks::OtherEnd(endpoint));
class SliceEdgeLinks {
public:
    static constexpr uint32 NoEndpoint = NumericLimits<uint32>::Max();

    // endpoints는 선마다 둘이고 유한하다. 이 객체보다 오래 살아야 한다.
    SliceEdgeLinks(Span<const Vec2d> endpoints, Allocator& allocator) noexcept;

    // 한 번만 부른다. 오류: 할당 실패 OutOfMemory.
    Result<void> Build() noexcept;

    static constexpr uint32 OtherEnd(uint32 endpoint) noexcept {
        return endpoint ^ 1u;
    }

    // 같은 매듭에서 이어지는 끝점이다. 막힌 끝이면 NoEndpoint다.
    uint32 PartnerOf(uint32 endpoint) const noexcept {
        return partner_[endpoint];
    }

    uint32 NodeOf(uint32 endpoint) const noexcept {
        return nodeOf_[endpoint];
    }

    usize NodeCount() const noexcept {
        return nodePoints_.Size();
    }

    // 두 끝이 같은 매듭인 선이다. 이을 것이 없다.
    bool HasNoLength(usize edge) const noexcept {
        return nodeOf_[edge * 2] == nodeOf_[edge * 2 + 1];
    }

private:
    // 매듭 하나에 모인 끝점이다.
    struct NodeEnd {
        uint32 endpoint = 0;
        // 매듭에서 선이 뻗는 방향이다. 시계 방향으로 갈수록 커진다.
        double turn = 0.0;
        // 매듭으로 들어오는 선이면 true다.
        bool arrives = false;
    };

    Result<void> AssignNodes() noexcept;
    Result<void> GatherEnds() noexcept;
    Result<void> JoinOddNodes() noexcept;
    uint32 FindNearestOddNode(uint32 node) const noexcept;
    Result<void> SplitDeadEnds() noexcept;
    void FindSolidSide() noexcept;
    Result<void> LinkNode(uint32 node) noexcept;
    void LinkWedges() noexcept;
    void Link(uint32 first, uint32 second) noexcept;

    Span<const uint32> EndsOf(uint32 node) const noexcept {
        const usize first = firstEnd_[node];
        return ends_.View().Slice(first, firstEnd_[node + 1] - first);
    }

    Span<const Vec2d> endpoints_;
    Array<uint32> partner_;
    Array<uint32> nodeOf_;
    Array<Vec2d> nodePoints_;
    // 매듭마다 남은 끝점 수다. 길이가 없는 선은 세지 않는다.
    Array<uint32> degree_;
    // 매듭의 끝점은 ends_의 firstEnd_[매듭]부터 firstEnd_[매듭 + 1] 앞까지다.
    Array<usize> firstEnd_;
    Array<uint32> ends_;
    // 막다른 가지에 든 선이다. 닫힌 줄의 짝짓기에 끼지 않는다.
    Array<bool> deadEnd_;
    // 끝점이 홀수인 매듭과, 그 번호를 이 배열의 자리로 찾는 격자다.
    Array<uint32> oddNodes_;
    PointGrid oddGrid_;
    // 매듭 하나를 잇는 동안만 쓴다.
    Array<NodeEnd> around_;
    Array<uint32> waiting_;
    // 선의 끝이 아니라 시작이 매듭으로 들어오는 쪽이면 true다(모든 선이 거꾸로인 입력).
    bool reversed_ = false;
};

} // namespace rocks::detail
