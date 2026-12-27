// 자른 선의 매듭과 짝이다(Docs/Design/DynamicMesh 3.5절 2단계).
#include "SliceEdgeLinks.h"

#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

namespace rocks::detail {
namespace {

// UE EdgeMatchTolerance다(cm).
constexpr double NodeJoinTolerance = 0.01;
constexpr double NodeJoinDistanceSquared = NodeJoinTolerance * NodeJoinTolerance;
// 방향 값은 한 바퀴에 4다.
constexpr double FullTurn = 4.0;
// 방향이 이보다 가까운 두 선은 겹친 것으로 본다. 짧은 선은 float 자리의 반올림만큼 기운다.
constexpr double SameTurnTolerance = 1.0e-5;

struct PointKey {
    uint64 x;
    uint64 y;

    friend constexpr bool operator==(const PointKey&, const PointKey&) noexcept = default;
};

struct PointKeyHash {
    uint64 operator()(const PointKey& key) const noexcept {
        return HashCombine(MixHash(key.x), key.y);
    }
};

PointKey MakePointKey(const Vec2d& point) noexcept {
    // 0을 더해 -0과 0을 같은 값으로 만든다.
    return PointKey{platform::BitCast<uint64>(point.x + 0.0),
                    platform::BitCast<uint64>(point.y + 0.0)};
}

// 방향의 차례 값이다(-4–0). 각도 대신 사칙 연산만 쓰므로 같은 방향은 늘 같은 값이다.
double ClockwiseTurn(const Vec2d& direction) noexcept {
    const double along = direction.x / (math::Abs(direction.x) + math::Abs(direction.y));
    return direction.y >= 0.0 ? along - 1.0 : -3.0 - along;
}

Vec3d GridPoint(const Vec2d& point) noexcept {
    return Vec3d(point.x, point.y, 0.0);
}

// 거리와 번호의 차례다. 두 매듭을 바꿔도 같은 값이라 서로 가장 가까운 짝이 늘 있다.
struct PairOrder {
    double distance = 0.0;
    uint32 low = 0;
    uint32 high = 0;

    bool IsBefore(const PairOrder& other) const noexcept {
        if (distance != other.distance) {
            return distance < other.distance;
        }
        return low != other.low ? low < other.low : high < other.high;
    }
};

} // namespace

SliceEdgeLinks::SliceEdgeLinks(Span<const Vec2d> endpoints, Allocator& allocator) noexcept
    : endpoints_(endpoints), partner_(allocator), nodeOf_(allocator), nodePoints_(allocator),
      degree_(allocator), firstEnd_(allocator), ends_(allocator), deadEnd_(allocator),
      oddNodes_(allocator), oddGrid_(allocator, NodeJoinTolerance), around_(allocator),
      waiting_(allocator) {
}

Result<void> SliceEdgeLinks::Build() noexcept {
    if (auto resized = partner_.TryResize(endpoints_.Size()); !resized) {
        return resized;
    }
    for (uint32& partner : partner_) {
        partner = NoEndpoint;
    }

    if (auto assigned = AssignNodes(); !assigned) {
        return assigned;
    }
    if (auto gathered = GatherEnds(); !gathered) {
        return gathered;
    }
    if (auto joined = JoinOddNodes(); !joined) {
        return joined;
    }
    if (auto split = SplitDeadEnds(); !split) {
        return split;
    }

    FindSolidSide();
    for (usize node = 0; node < nodePoints_.Size(); ++node) {
        if (auto linked = LinkNode(static_cast<uint32>(node)); !linked) {
            return linked;
        }
    }

    return Result<void>::Success();
}

// 같은 모서리를 자른 점은 값이 똑같다. 그래서 먼저 똑같은 자리끼리만 묶는다. 허용 거리로 묶으면 그
// 거리보다 짧은 선이 사라진다.
Result<void> SliceEdgeLinks::AssignNodes() noexcept {
    HashMap<PointKey, uint32, PointKeyHash> nodes(nodeOf_.GetAllocator());
    if (auto reserved = nodes.Reserve(endpoints_.Size()); !reserved) {
        return reserved;
    }
    if (auto resized = nodeOf_.TryResize(endpoints_.Size()); !resized) {
        return resized;
    }

    for (usize endpoint = 0; endpoint < endpoints_.Size(); ++endpoint) {
        const auto newNode = static_cast<uint32>(nodePoints_.Size());
        auto found = nodes.FindOrAdd(MakePointKey(endpoints_[endpoint]), newNode);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        nodeOf_[endpoint] = *found.Value().value;
        if (nodeOf_[endpoint] == newNode) {
            if (auto pushed = nodePoints_.TryPushBack(endpoints_[endpoint]); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SliceEdgeLinks::GatherEnds() noexcept {
    const usize nodeCount = nodePoints_.Size();
    degree_.Clear();
    firstEnd_.Clear();
    if (auto resized = degree_.TryResize(nodeCount); !resized) {
        return resized;
    }
    if (auto resized = firstEnd_.TryResize(nodeCount + 1); !resized) {
        return resized;
    }
    if (auto resized = ends_.TryResize(endpoints_.Size()); !resized) {
        return resized;
    }

    for (usize endpoint = 0; endpoint < endpoints_.Size(); ++endpoint) {
        if (!HasNoLength(endpoint / 2)) {
            ++degree_[nodeOf_[endpoint]];
        }
    }

    // firstEnd_를 매듭의 끝 자리로 채운 뒤 뒤에서부터 넣으면 시작 자리가 된다.
    usize total = 0;
    for (usize node = 0; node < nodeCount; ++node) {
        total += degree_[node];
        firstEnd_[node] = total;
    }
    firstEnd_[nodeCount] = total;
    for (usize endpoint = endpoints_.Size(); endpoint-- > 0;) {
        if (!HasNoLength(endpoint / 2)) {
            ends_[--firstEnd_[nodeOf_[endpoint]]] = static_cast<uint32>(endpoint);
        }
    }

    return Result<void>::Success();
}

// 닫힌 메시라면 매듭마다 끝점이 짝수다. 홀수인 매듭은 조금 어긋나게 만든 이웃이 있을 수 있으므로,
// 허용 거리 안에서 서로 가장 가까운 둘을 합친다.
Result<void> SliceEdgeLinks::JoinOddNodes() noexcept {
    for (usize node = 0; node < nodePoints_.Size(); ++node) {
        if (degree_[node] % 2 == 0) {
            continue;
        }
        if (auto pushed = oddNodes_.TryPushBack(static_cast<uint32>(node)); !pushed) {
            return pushed;
        }
        if (auto added = oddGrid_.TryAdd(GridPoint(nodePoints_[node])); !added) {
            return added;
        }
    }

    // 가장 가까운 이웃을 따라가면 거리가 늘 줄어들므로 서로 가장 가까운 두 매듭에서 멈춘다. 어느
    // 매듭에서 시작해도 짝이 같다.
    bool joined = false;
    Array<uint32> joinedTo(nodeOf_.GetAllocator());
    for (const uint32 start : oddNodes_) {
        uint32 node = start;
        while (degree_[start] % 2 != 0) {
            const uint32 nearest = FindNearestOddNode(node);
            if (nearest == NoEndpoint) {
                break;
            }
            if (FindNearestOddNode(nearest) != node) {
                node = nearest;
                continue;
            }

            if (!joined) {
                if (auto resized = joinedTo.TryResize(nodePoints_.Size()); !resized) {
                    return resized;
                }
                for (usize index = 0; index < joinedTo.Size(); ++index) {
                    joinedTo[index] = static_cast<uint32>(index);
                }
                joined = true;
            }

            // 짝수로 만들어 다시 고르지 않게 한다. 정확한 수는 GatherEnds가 다시 센다.
            degree_[node] = 0;
            degree_[nearest] = 0;
            joinedTo[nearest] = node;
            node = start;
        }
    }

    if (!joined) {
        return Result<void>::Success();
    }

    for (uint32& node : nodeOf_) {
        node = joinedTo[node];
    }
    return GatherEnds();
}

uint32 SliceEdgeLinks::FindNearestOddNode(uint32 node) const noexcept {
    uint32 nearest = NoEndpoint;
    PairOrder best;
    oddGrid_.VisitNear(GridPoint(nodePoints_[node]), [&](uint32 index) noexcept {
        const uint32 other = oddNodes_[index];
        if (other == node || degree_[other] % 2 == 0) {
            return;
        }

        const PairOrder order{DistanceSquared(nodePoints_[node], nodePoints_[other]),
                              math::Min(node, other), math::Max(node, other)};
        if (order.distance <= NodeJoinDistanceSquared &&
            (nearest == NoEndpoint || order.IsBefore(best))) {
            nearest = other;
            best = order;
        }
    });

    return nearest;
}

// 끝이 막힌 가지를 표시한다. 열린 메시의 줄과, 닫힌 줄에 달린 가시다.
Result<void> SliceEdgeLinks::SplitDeadEnds() noexcept {
    if (auto resized = deadEnd_.TryResize(endpoints_.Size() / 2); !resized) {
        return resized;
    }

    waiting_.Clear();
    for (usize node = 0; node < degree_.Size(); ++node) {
        if (degree_[node] == 1) {
            if (auto pushed = waiting_.TryPushBack(static_cast<uint32>(node)); !pushed) {
                return pushed;
            }
        }
    }

    for (usize index = 0; index < waiting_.Size(); ++index) {
        // 반대쪽 끝부터 온 가지가 이미 이 매듭의 선을 가져갔을 수 있다.
        const uint32 node = waiting_[index];
        if (degree_[node] != 1) {
            continue;
        }

        for (const uint32 endpoint : EndsOf(node)) {
            if (deadEnd_[endpoint / 2]) {
                continue;
            }

            deadEnd_[endpoint / 2] = true;
            degree_[node] = 0;
            const uint32 next = nodeOf_[OtherEnd(endpoint)];
            --degree_[next];
            if (degree_[next] == 1) {
                if (auto pushed = waiting_.TryPushBack(next); !pushed) {
                    return pushed;
                }
            }
            break;
        }
    }

    return Result<void>::Success();
}

// 선은 속이 찬 쪽을 왼쪽에 둔다. 평면의 두 축을 어떻게 잡았는지와 메시가 뒤집혔는지에 따라 모두
// 거꾸로일 수 있다. 닫힌 줄의 넓이 합은 속이 찬 넓이이므로 부호로 가린다.
void SliceEdgeLinks::FindSolidSide() noexcept {
    double doubleArea = 0.0;
    for (usize edge = 0; edge < deadEnd_.Size(); ++edge) {
        if (!deadEnd_[edge]) {
            doubleArea += Cross(endpoints_[edge * 2] - endpoints_[0],
                                endpoints_[edge * 2 + 1] - endpoints_[0]);
        }
    }

    reversed_ = doubleArea < 0.0;
}

Result<void> SliceEdgeLinks::LinkNode(uint32 node) noexcept {
    around_.Clear();
    uint32 waitingDeadEnd = NoEndpoint;
    for (const uint32 endpoint : EndsOf(node)) {
        if (deadEnd_[endpoint / 2]) {
            // 막다른 가지는 어떻게 이어도 닫히지 않는다.
            if (waitingDeadEnd == NoEndpoint) {
                waitingDeadEnd = endpoint;
            } else {
                Link(waitingDeadEnd, endpoint);
                waitingDeadEnd = NoEndpoint;
            }
            continue;
        }

        NodeEnd end;
        end.endpoint = endpoint;
        end.turn = ClockwiseTurn(endpoints_[OtherEnd(endpoint)] - endpoints_[endpoint]);
        end.arrives = (endpoint % 2 == 1) != reversed_;
        if (auto pushed = around_.TryPushBack(end); !pushed) {
            return pushed;
        }
    }

    if (around_.Size() < 2) {
        return Result<void>::Success();
    }
    if (around_.Size() == 2) {
        Link(around_[0].endpoint, around_[1].endpoint);
        return Result<void>::Success();
    }

    waiting_.Clear();
    if (auto reserved = waiting_.TryReserve(around_.Size()); !reserved) {
        return reserved;
    }
    LinkWedges();
    return Result<void>::Success();
}

// 들어온 선에서 시계 방향으로 나가는 선까지가 속이 찬 쐐기다. 괄호를 맞추듯 짝을 지으면 어느 두
// 짝도 서로 가로지르지 않는다.
void SliceEdgeLinks::LinkWedges() noexcept {
    algo::Sort(around_.View(), [](const NodeEnd& a, const NodeEnd& b) noexcept {
        if (a.turn != b.turn) {
            return a.turn < b.turn;
        }
        if (a.arrives != b.arrives) {
            return b.arrives;
        }
        // 같은 메시가 두 번 들면 똑같은 선이 겹친다. 들어온 쪽만 거꾸로 놓으면 번호가 작은
        // 선끼리 짝이 되어, 한 줄이 두 벌을 번갈아 지나지 않는다.
        return a.arrives ? a.endpoint > b.endpoint : a.endpoint < b.endpoint;
    });

    // 겹친 두 선은 맞닿은 두 덩어리의 벽이다. 앞 쐐기를 닫고 나서 뒤 쐐기를 연다.
    const usize count = around_.Size();
    for (usize index = 0; index < count; ++index) {
        NodeEnd& end = around_[index];
        NodeEnd& next = around_[(index + 1) % count];
        const double gap = next.turn - end.turn + (index + 1 == count ? FullTurn : 0.0);
        if (end.arrives && !next.arrives && gap < SameTurnTolerance) {
            const NodeEnd previous = end;
            end = next;
            next = previous;
        }
    }

    // 두 바퀴를 돌면 끝에서 열린 쐐기가 앞쪽에서 닫힌다. 자리는 around_의 번호다.
    for (usize step = 0; step < count * 2; ++step) {
        const auto index = static_cast<uint32>(step % count);
        const NodeEnd& end = around_[index];
        if (end.arrives) {
            if (step < count) {
                (void)waiting_.TryPushBack(end.endpoint);
            }
        } else if (partner_[end.endpoint] == NoEndpoint && !waiting_.IsEmpty()) {
            Link(waiting_.Last(), end.endpoint);
            (void)waiting_.TryPopBack();
        }
    }

    // 방향이 고르지 않은 메시에서는 같은 쪽의 끝점만 남는다. 이웃끼리 이으면 가로지르지 않는다.
    uint32 left = NoEndpoint;
    for (const NodeEnd& end : around_) {
        if (partner_[end.endpoint] != NoEndpoint) {
            continue;
        }
        if (left == NoEndpoint) {
            left = end.endpoint;
        } else {
            Link(left, end.endpoint);
            left = NoEndpoint;
        }
    }
}

void SliceEdgeLinks::Link(uint32 first, uint32 second) noexcept {
    partner_[first] = second;
    partner_[second] = first;
}

} // namespace rocks::detail
