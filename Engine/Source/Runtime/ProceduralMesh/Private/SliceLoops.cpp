// 자른 선 잇기다(Docs/Design/DynamicMesh 3.5절 2단계).
#include "SliceEdgeLinks.h"
#include "SliceLoops.h"

#include <Base/NumericLimits.h>

namespace rocks::detail {
namespace {

// 다각형이 되는 가장 적은 점 수다.
constexpr usize MinimumLoopPoints = 3;

class SliceLoopFinder {
public:
    SliceLoopFinder(Span<const Vec2d> endpoints, SliceLoopSet& out) noexcept
        : links_(endpoints, out.points.GetAllocator()), out_(out), used_(out.points.GetAllocator()),
          chainPosition_(out.points.GetAllocator()), chain_(out.points.GetAllocator()),
          edgeCount_(endpoints.Size() / 2) {
    }

    Result<void> Run() noexcept {
        if (auto prepared = Prepare(); !prepared) {
            return prepared;
        }

        // 막힌 끝에서 시작하는 줄을 먼저 걷어 내면 나머지는 모두 닫힌 줄이다.
        for (usize endpoint = 0; endpoint < edgeCount_ * 2; ++endpoint) {
            const auto start = static_cast<uint32>(endpoint);
            if (used_[endpoint / 2] || links_.PartnerOf(start) != SliceEdgeLinks::NoEndpoint) {
                continue;
            }
            if (auto followed = FollowOpenChain(start); !followed) {
                return followed;
            }
        }
        for (usize edge = 0; edge < edgeCount_; ++edge) {
            if (used_[edge]) {
                continue;
            }
            if (auto followed = FollowLoop(static_cast<uint32>(edge * 2)); !followed) {
                return followed;
            }
        }

        return Result<void>::Success();
    }

private:
    // chainPosition_에서 줄이 지나지 않은 매듭의 값이다.
    static constexpr usize NotInChain = NumericLimits<usize>::Max();

    Result<void> Prepare() noexcept {
        if (auto built = links_.Build(); !built) {
            return built;
        }
        if (auto resized = used_.TryResize(edgeCount_); !resized) {
            return resized;
        }
        if (auto resized = chainPosition_.TryResize(links_.NodeCount()); !resized) {
            return resized;
        }
        if (auto reserved = chain_.TryReserve(edgeCount_); !reserved) {
            return reserved;
        }

        for (usize edge = 0; edge < edgeCount_; ++edge) {
            used_[edge] = links_.HasNoLength(edge);
        }
        for (usize& position : chainPosition_) {
            position = NotInChain;
        }
        return Result<void>::Success();
    }

    Result<void> FollowLoop(uint32 start) noexcept {
        chain_.Clear();
        uint32 point = start;
        do {
            used_[point / 2] = true;
            if (auto pushed = chain_.TryPushBack(point); !pushed) {
                return pushed;
            }
            point = links_.PartnerOf(SliceEdgeLinks::OtherEnd(point));
        } while (point != start);

        return TakeLoop(0);
    }

    // 막힌 끝에서 다른 막힌 끝까지 따라간다. 지나온 매듭에 다시 닿으면 그 사이는 닫힌 줄이다.
    Result<void> FollowOpenChain(uint32 start) noexcept {
        chain_.Clear();
        uint32 point = start;
        while (point != SliceEdgeLinks::NoEndpoint) {
            if (auto taken = TakeMeetingLoop(links_.NodeOf(point)); !taken) {
                return taken;
            }

            chainPosition_[links_.NodeOf(point)] = chain_.Size();
            if (auto pushed = chain_.TryPushBack(point); !pushed) {
                return pushed;
            }

            used_[point / 2] = true;
            const uint32 end = SliceEdgeLinks::OtherEnd(point);
            point = links_.PartnerOf(end);
            if (point == SliceEdgeLinks::NoEndpoint) {
                if (auto taken = TakeMeetingLoop(links_.NodeOf(end)); !taken) {
                    return taken;
                }
            }
        }

        if (!chain_.IsEmpty()) {
            ++out_.openChains;
        }
        TrimChain(0);
        return Result<void>::Success();
    }

    Result<void> TakeMeetingLoop(uint32 node) noexcept {
        const usize meeting = chainPosition_[node];
        if (meeting == NotInChain) {
            return Result<void>::Success();
        }
        if (auto taken = TakeLoop(meeting); !taken) {
            return taken;
        }

        TrimChain(meeting);
        return Result<void>::Success();
    }

    // 줄의 first부터 끝까지를 닫힌 줄로 넣는다.
    Result<void> TakeLoop(usize first) noexcept {
        const usize count = chain_.Size() - first;
        if (count < MinimumLoopPoints) {
            return Result<void>::Success();
        }
        if (auto appended = out_.points.TryAppend(chain_.View().Slice(first, count)); !appended) {
            return appended;
        }
        return out_.ends.TryPushBack(out_.points.Size());
    }

    // 줄을 앞의 count개만 남긴다.
    void TrimChain(usize count) noexcept {
        while (chain_.Size() > count) {
            chainPosition_[links_.NodeOf(chain_.Last())] = NotInChain;
            (void)chain_.TryPopBack();
        }
    }

    SliceEdgeLinks links_;
    SliceLoopSet& out_;
    Array<bool> used_;
    // 매듭마다 지금 열린 줄에서의 자리다.
    Array<usize> chainPosition_;
    // 선마다 들어간 쪽의 끝점이다.
    Array<uint32> chain_;
    usize edgeCount_;
};

} // namespace

Result<void> FindSliceLoops(Span<const Vec2d> endpoints, SliceLoopSet& out) noexcept {
    return SliceLoopFinder(endpoints, out).Run();
}

} // namespace rocks::detail
