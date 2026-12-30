// 갈라지지 않는 spline의 길(Docs/Design/Terrain 8.12.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSplinePath.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <TerrainTools/Spline/TerrainSplineLinks.h>

namespace rocks {

namespace {

constexpr uint32 SplinePathNone = TerrainSplinePath::None;
// 이보다 많이 이어진 점은 갈림길이다.
constexpr uint32 SplinePathLinks = 2;

// 한쪽으로 지나간 것이다. slots는 지나간 segment마다 떠난 쪽의 끝이고, points는 닿은 점이다.
struct SplineWalk {
    Array<uint32> slots{TerrainAllocator()};
    Array<uint32> points{TerrainAllocator()};
    // 시작한 점으로 돌아왔다.
    bool isLoop = false;
};

// seed에서 slot으로 떠나 갈림길이나 끝, seed까지 간다. 갈림길이 아닌 점은 이어진 끝이 둘
// 이하이므로 다시 만나는 점은 seed뿐이다.
Result<void> FollowSpline(const TerrainSplineLinks& links, uint32 seed, uint32 slot,
                          SplineWalk& walk) noexcept {
    while (slot != TerrainSplineLinks::None) {
        if (auto added = walk.slots.TryPushBack(slot); !added) {
            return added;
        }

        const uint32 reached = links.FarPoint(slot);
        if (reached == seed) {
            walk.isLoop = true;
            break;
        }

        if (reached == TerrainSplineLinks::None || links.Count(reached) > SplinePathLinks) {
            break;
        }

        if (auto added = walk.points.TryPushBack(reached); !added) {
            return added;
        }

        // 들어온 끝이 아닌 다른 끝으로 떠난다.
        const uint32 entered = TerrainSplineLinks::FarSlot(slot);
        slot = links.First(reached);
        if (slot == entered) {
            slot = links.Next(slot);
        }
    }

    return Result<void>::Success();
}

void ReverseSplineList(Array<uint32>& list) noexcept {
    for (usize index = 0; index < list.Size() / 2; ++index) {
        const uint32 kept = list[index];
        list[index] = list[list.Size() - 1 - index];
        list[list.Size() - 1 - index] = kept;
    }
}

// list[first]가 처음이 되게 돌린다. 앞부분과 뒷부분을 따로 뒤집고 전체를 뒤집은 것과 같다.
Result<void> RotateSplineList(Array<uint32>& list, usize first) noexcept {
    Array<uint32> rotated(TerrainAllocator());
    if (auto reserved = rotated.TryReserve(list.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < list.Size(); ++index) {
        (void)rotated.TryPushBack(list[(first + index) % list.Size()]);
    }

    list = Move(rotated);
    return Result<void>::Success();
}

usize FindInSplineList(const Array<uint32>& list, uint32 value) noexcept {
    usize index = 0;
    while (index < list.Size() && list[index] != value) {
        ++index;
    }

    return index;
}

// chosen이 모두 members에 있는지다. 길이 길고 많이 골라도 번호마다 한 번씩만 본다.
Result<bool> HoldsSplines(const Array<uint32>& members, const Array<uint32>& chosen) noexcept {
    uint32 count = 0;
    for (const uint32 index : chosen) {
        count = index >= count ? index + 1 : count;
    }

    Array<bool> isMember(TerrainAllocator());
    if (auto sized = isMember.TryResize(count); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    for (bool& flag : isMember) {
        flag = false;
    }

    for (const uint32 index : members) {
        if (index < count) {
            isMember[index] = true;
        }
    }

    for (const uint32 index : chosen) {
        if (!isMember[index]) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

} // namespace

Result<void> TerrainSplinePath::Walk(const TerrainSplineLinks& links, uint32 seed) noexcept {
    const uint32 first = links.First(seed);
    const uint32 count = links.Count(seed);
    if (count == 0 || count > SplinePathLinks) {
        for (uint32 slot = first; slot != TerrainSplineLinks::None; slot = links.Next(slot)) {
            const uint32 segment = TerrainSplineLinks::SegmentOf(slot);
            // 자기에게 이어진 segment는 두 끝이 나란하다.
            const bool isTwin = !members_.segments.IsEmpty() &&
                                members_.segments[members_.segments.Size() - 1] == segment;
            if (auto added =
                    isTwin ? Result<void>::Success() : members_.segments.TryPushBack(segment);
                !added) {
                return added;
            }
        }

        return members_.points.TryPushBack(seed);
    }

    // 뒤집은 앞쪽 + seed + 뒤쪽이 길이다.
    SplineWalk before;
    SplineWalk after;
    auto walked = FollowSpline(links, seed, first, before);
    if (walked && !before.isLoop) {
        walked = FollowSpline(links, seed, links.Next(first), after);
    }

    if (!walked) {
        return walked;
    }

    ReverseSplineList(before.slots);
    for (uint32& slot : before.slots) {
        slot = TerrainSplineLinks::FarSlot(slot);
    }

    Array<uint32> slots = Move(before.slots);
    Array<uint32> points = Move(before.points);
    ReverseSplineList(points);
    auto joined = points.TryPushBack(seed);
    if (joined) {
        joined = slots.TryAppend(after.slots);
    }

    if (joined) {
        joined = points.TryAppend(after.points);
    }

    if (!joined) {
        return joined;
    }

    usize lowest = 0;
    for (usize index = 1; index < slots.Size(); ++index) {
        if (TerrainSplineLinks::SegmentOf(slots[index]) <
            TerrainSplineLinks::SegmentOf(slots[lowest])) {
            lowest = index;
        }
    }

    const uint32 lead = slots[lowest];
    if (!TerrainSplineLinks::IsStart(lead)) {
        ReverseSplineList(slots);
        ReverseSplineList(points);
        lowest = slots.Size() - 1 - lowest;
    }

    if (before.isLoop) {
        const uint32 start =
            TerrainSplineLinks::IsStart(lead) ? links.PointOf(lead) : links.FarPoint(lead);
        joined = RotateSplineList(slots, lowest);
        if (joined) {
            joined = RotateSplineList(points, FindInSplineList(points, start));
        }

        if (!joined) {
            return joined;
        }
    }

    for (uint32& slot : slots) {
        slot = TerrainSplineLinks::SegmentOf(slot);
    }

    members_.points = Move(points);
    members_.segments = Move(slots);
    return Result<void>::Success();
}

Result<void> TerrainSplinePath::Build(const TerrainSplineLinks& links,
                                      const TerrainSplineIndices& chosen) noexcept {
    constexpr uint32 Ends = 2;
    members_.points.Clear();
    members_.segments.Clear();
    holdsChosen_ = false;
    uint32 seed = SplinePathNone;
    if (!chosen.points.IsEmpty()) {
        seed = chosen.points[chosen.points.Size() - 1];
    } else if (!chosen.segments.IsEmpty()) {
        const uint32 slot = chosen.segments[chosen.segments.Size() - 1] * Ends;
        seed = links.PointOf(slot);
        // 시작이 갈림길이면 끝에서 간다. 둘 다 갈림길이면 이 segment는 시작의 것이다.
        const uint32 end = links.FarPoint(slot);
        if (seed == TerrainSplineLinks::None ||
            (links.Count(seed) > SplinePathLinks && end != TerrainSplineLinks::None &&
             links.Count(end) <= SplinePathLinks)) {
            seed = end;
        }
    }

    if (seed == SplinePathNone) {
        return Result<void>::Success(); // 고른 것이 없거나, 두 끝이 모두 없는 손상된 segment다
    }

    auto built = Walk(links, seed);
    for (const bool isSegment : {false, true}) {
        if (!built) {
            break;
        }

        const auto holds = HoldsSplines(isSegment ? members_.segments : members_.points,
                                        isSegment ? chosen.segments : chosen.points);
        built = holds ? Result<void>::Success() : Result<void>::Failure(holds.Error());
        holdsChosen_ = holds && holds.Value() && (!isSegment || holdsChosen_);
    }

    if (!built) {
        members_.points.Clear();
        members_.segments.Clear();
        holdsChosen_ = false;
    }

    return built;
}

uint32 TerrainSplinePath::Find(const TerrainSplineIndices& chosen,
                               TerrainSplineStep step) const noexcept {
    const bool isSegment = !chosen.segments.IsEmpty();
    const Array<uint32>& path = isSegment ? members_.segments : members_.points;
    const Array<uint32>& picked = isSegment ? chosen.segments : chosen.points;
    if (!holdsChosen_ || path.IsEmpty() || picked.IsEmpty()) {
        return None;
    }

    if (step == TerrainSplineStep::First || step == TerrainSplineStep::Last) {
        const uint32 end = step == TerrainSplineStep::First ? path[0] : path[path.Size() - 1];
        return picked.Contains(end) ? None : end;
    }

    const usize last = FindInSplineList(path, picked[picked.Size() - 1]);
    const bool isBackward =
        step == TerrainSplineStep::Previous || step == TerrainSplineStep::AddPrevious;
    const bool isAtEnd = isBackward ? last == 0 : last + 1 == path.Size();
    if (isAtEnd) {
        return None;
    }

    const uint32 found = path[isBackward ? last - 1 : last + 1];
    const bool isAdding =
        step == TerrainSplineStep::AddPrevious || step == TerrainSplineStep::AddNext;
    return isAdding && picked.Contains(found) ? None : found;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
