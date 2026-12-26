// 자른 선 잇기다(Docs/Design/DynamicMesh 3.5절 2단계).
#include "PointGrid.h"
#include "SliceLoops.h"

#include <Base/NumericLimits.h>
#include <Core/Math/Vector3.h>

namespace rocks::detail {
namespace {

// UE EdgeMatchTolerance다(cm).
constexpr double EndpointJoinTolerance = 0.01;
constexpr double EndpointJoinDistanceSquared = EndpointJoinTolerance * EndpointJoinTolerance;
// 다각형이 되는 가장 적은 점 수다.
constexpr usize MinimumLoopPoints = 3;

class SliceLoopFinder {
public:
    SliceLoopFinder(Span<const Vec2d> endpoints, SliceLoopSet& out) noexcept
        : endpoints_(endpoints), out_(out), used_(out.points.GetAllocator()),
          chainPosition_(out.points.GetAllocator()), chain_(out.points.GetAllocator()),
          grid_(out.points.GetAllocator(), EndpointJoinTolerance) {
    }

    Result<void> Run() noexcept {
        if (auto prepared = Prepare(); !prepared) {
            return prepared;
        }

        for (usize edge = 0; edge < used_.Size(); ++edge) {
            if (used_[edge]) {
                continue;
            }
            if (auto followed = FollowEdge(edge); !followed) {
                return followed;
            }
        }

        return Result<void>::Success();
    }

private:
    // chainPosition_에서 줄에 없는 끝점의 값이다.
    static constexpr usize NotInChain = NumericLimits<usize>::Max();
    static constexpr uint32 NoEndpoint = NumericLimits<uint32>::Max();

    Result<void> Prepare() noexcept {
        const usize edgeCount = endpoints_.Size() / 2;
        if (auto resized = used_.TryResize(edgeCount); !resized) {
            return resized;
        }
        if (auto resized = chainPosition_.TryResize(endpoints_.Size()); !resized) {
            return resized;
        }
        if (auto reserved = chain_.TryReserve(edgeCount + 1); !reserved) {
            return reserved;
        }
        if (auto reserved = grid_.TryReserve(endpoints_.Size()); !reserved) {
            return reserved;
        }

        for (usize endpoint = 0; endpoint < endpoints_.Size(); ++endpoint) {
            chainPosition_[endpoint] = NotInChain;
            if (auto added = grid_.TryAdd(GridPoint(endpoint)); !added) {
                return added;
            }
        }

        // 평면에 놓았을 때 길이가 없는 선은 이을 것이 없다.
        for (usize edge = 0; edge < edgeCount; ++edge) {
            used_[edge] = endpoints_[edge * 2] == endpoints_[edge * 2 + 1];
        }

        return Result<void>::Success();
    }

    Vec3d GridPoint(usize endpoint) const noexcept {
        return Vec3d(endpoints_[endpoint].x, endpoints_[endpoint].y, 0.0);
    }

    // 선 하나에서 시작해 이을 수 있는 데까지 잇는다. 지나온 점에 다시 닿으면 그 사이를 닫힌 줄로
    // 떼어 내고 닿은 점에서 계속한다. 막히면 줄을 뒤집어 반대쪽 끝도 한 번 이어 본다.
    Result<void> FollowEdge(usize edge) noexcept {
        used_[edge] = true;
        if (auto pushed = PushChain(static_cast<uint32>(edge * 2)); !pushed) {
            return pushed;
        }
        if (auto pushed = PushChain(static_cast<uint32>(edge * 2 + 1)); !pushed) {
            return pushed;
        }

        bool reversed = false;
        while (true) {
            const usize meeting = FindMeetingPoint();
            if (meeting != NotInChain) {
                if (auto taken = TakeLoop(meeting); !taken) {
                    return taken;
                }
                continue;
            }

            const uint32 next = FindUnusedEndpoint();
            if (next != NoEndpoint) {
                used_[next / 2] = true;
                if (auto pushed = PushChain(OtherEnd(next)); !pushed) {
                    return pushed;
                }
                continue;
            }

            if (reversed || chain_.Size() == 1) {
                break;
            }

            ReverseChain();
            reversed = true;
        }

        if (chain_.Size() > 1) {
            ++out_.openChains;
        }
        TrimChain(0);
        return Result<void>::Success();
    }

    static uint32 OtherEnd(uint32 endpoint) noexcept {
        return endpoint % 2 == 0 ? endpoint + 1 : endpoint - 1;
    }

    Result<void> PushChain(uint32 endpoint) noexcept {
        if (auto pushed = chain_.TryPushBack(endpoint); !pushed) {
            return pushed;
        }
        chainPosition_[endpoint] = chain_.Size() - 1;
        return Result<void>::Success();
    }

    // 줄을 앞의 count개만 남긴다.
    void TrimChain(usize count) noexcept {
        while (chain_.Size() > count) {
            chainPosition_[chain_.Last()] = NotInChain;
            (void)chain_.TryPopBack();
        }
    }

    void ReverseChain() noexcept {
        const usize count = chain_.Size();
        for (usize front = 0; front < count / 2; ++front) {
            const uint32 endpoint = chain_[front];
            chain_[front] = chain_[count - 1 - front];
            chain_[count - 1 - front] = endpoint;
        }
        for (usize position = 0; position < count; ++position) {
            chainPosition_[chain_[position]] = position;
        }
    }

    // 줄의 끝과 만나는 앞쪽 점의 자리다. 바로 앞의 점은 짧은 선의 다른 끝일 수 있으므로 보지
    // 않는다.
    usize FindMeetingPoint() const noexcept {
        usize meeting = NotInChain;
        double nearest = EndpointJoinDistanceSquared;
        const uint32 end = chain_.Last();
        grid_.VisitNear(GridPoint(end), [&](uint32 endpoint) noexcept {
            const usize position = chainPosition_[endpoint];
            if (position == NotInChain || position + 2 >= chain_.Size()) {
                return;
            }

            const double distance = DistanceSquared(endpoints_[endpoint], endpoints_[end]);
            if (distance < nearest || (distance == nearest && meeting == NotInChain)) {
                nearest = distance;
                meeting = position;
            }
        });

        return meeting;
    }

    uint32 FindUnusedEndpoint() const noexcept {
        uint32 found = NoEndpoint;
        double nearest = EndpointJoinDistanceSquared;
        const uint32 end = chain_.Last();
        grid_.VisitNear(GridPoint(end), [&](uint32 endpoint) noexcept {
            if (used_[endpoint / 2]) {
                return;
            }

            // 거리가 같으면 번호가 작은 끝점이다.
            const double distance = DistanceSquared(endpoints_[endpoint], endpoints_[end]);
            if (distance < nearest || (distance == nearest && endpoint < found)) {
                nearest = distance;
                found = endpoint;
            }
        });

        return found;
    }

    // meeting부터 끝 바로 앞까지를 닫힌 줄로 떼어 낸다. 끝은 meeting과 같은 자리다.
    Result<void> TakeLoop(usize meeting) noexcept {
        const usize count = chain_.Size() - 1 - meeting;
        if (count >= MinimumLoopPoints) {
            const Span<const uint32> loop = chain_.View().Slice(meeting, count);
            if (auto appended = out_.points.TryAppend(loop); !appended) {
                return appended;
            }
            if (auto pushed = out_.ends.TryPushBack(out_.points.Size()); !pushed) {
                return pushed;
            }
        }

        TrimChain(meeting + 1);
        return Result<void>::Success();
    }

    Span<const Vec2d> endpoints_;
    SliceLoopSet& out_;
    Array<bool> used_;
    // 끝점마다 지금 줄에서의 자리다.
    Array<usize> chainPosition_;
    Array<uint32> chain_;
    PointGrid grid_;
};

} // namespace

Result<void> FindSliceLoops(Span<const Vec2d> endpoints, SliceLoopSet& out) noexcept {
    return SliceLoopFinder(endpoints, out).Run();
}

} // namespace rocks::detail
