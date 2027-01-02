#include "GraphLoops.h"

// 서로 오갈 수 있는 묶음을 찾는다(Tarjan). 깊은 그래프에서 호출 스택이 넘치지 않게 쌓기를 직접
// 한다.
namespace rocks::nodegraph::detail {

namespace {

struct LoopVisit {
    // 만난 차례다(1부터). 0이면 아직 만나지 않았다.
    uint32 order = 0;
    // 여기서 갈 수 있는, 아직 묶이지 않은 것 가운데 가장 앞의 차례다.
    uint32 lowest = 0;
    // 다음에 볼 targets의 자리다.
    uint32 next = 0;
    bool isOpen = false;
};

} // namespace

Result<void> FindGraphLoops(Span<const uint32> firsts, Span<const uint32> targets,
                            Array<bool>& onLoop) noexcept {
    const usize count = firsts.Size() - 1;
    Allocator& allocator = onLoop.GetAllocator();
    Array<LoopVisit> visits(allocator);
    Array<uint32> path(allocator);
    Array<uint32> open(allocator);
    onLoop.Clear();
    auto sized = onLoop.TryResize(count);
    if (sized) {
        sized = visits.TryResize(count);
    }

    if (!sized) {
        return sized;
    }

    for (bool& isOn : onLoop) {
        isOn = false;
    }

    uint32 order = 0;
    const auto enter = [&](uint32 at) noexcept -> Result<void> {
        visits[at] = {.order = ++order, .lowest = order, .next = firsts[at], .isOpen = true};
        if (auto pushed = path.TryPushBack(at); !pushed) {
            return pushed;
        }

        return open.TryPushBack(at);
    };
    for (uint32 start = 0; start < count; ++start) {
        if (visits[start].order != 0) {
            continue;
        }

        if (auto entered = enter(start); !entered) {
            return entered;
        }

        while (!path.IsEmpty()) {
            const uint32 at = path.Last();
            LoopVisit& visit = visits[at];
            if (visit.next < firsts[at + 1]) {
                const uint32 to = targets[visit.next++];
                onLoop[at] = onLoop[at] || to == at;
                if (visits[to].order == 0) {
                    if (auto entered = enter(to); !entered) {
                        return entered;
                    }
                } else if (visits[to].isOpen && visits[to].order < visit.lowest) {
                    visit.lowest = visits[to].order;
                }

                continue;
            }

            (void)path.TryPopBack();
            if (!path.IsEmpty() && visit.lowest < visits[path.Last()].lowest) {
                visits[path.Last()].lowest = visit.lowest;
            }

            if (visit.lowest != visit.order) {
                continue;
            }

            // at에서 시작한 묶음을 닫는다. 둘 이상이면 모두 고리 위다.
            const bool isGroup = open.Last() != at;
            uint32 member = at;
            do {
                member = open.Last();
                (void)open.TryPopBack();
                visits[member].isOpen = false;
                onLoop[member] = onLoop[member] || isGroup;
            } while (member != at);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::nodegraph::detail
