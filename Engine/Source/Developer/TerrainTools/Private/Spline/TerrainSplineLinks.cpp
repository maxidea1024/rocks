// 점에 이어진 segment들(Docs/Design/Terrain 8.12.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <TerrainTools/Spline/TerrainSplineLinks.h>

#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <TerrainTools/Spline/TerrainSplineIndices.h>

namespace rocks {

namespace {

constexpr uint32 SplineLinkEnds = 2;

Result<void> ClearSplineFlags(Array<bool>& flags, usize count) noexcept {
    auto sized = flags.TryResize(count);
    if (sized) {
        for (bool& flag : flags) {
            flag = false;
        }
    }

    return sized;
}

} // namespace

Result<void> TerrainSplineLinks::Build(const TerrainSplineNetwork& network) noexcept {
    const usize pointCount = network.points.Size();
    const usize segmentCount = network.segments.Size();
    auto sized = heads_.TryResize(pointCount);
    if (sized) {
        sized = nexts_.TryResize(segmentCount * SplineLinkEnds);
    }

    if (sized) {
        sized = points_.TryResize(segmentCount * SplineLinkEnds);
    }

    if (!sized) {
        heads_.Clear();
        nexts_.Clear();
        points_.Clear();
        return sized;
    }

    for (uint32& head : heads_) {
        head = None;
    }

    // 뒤에서부터 앞에 끼워 목록의 순서가 된다.
    for (usize slot = segmentCount * SplineLinkEnds; slot > 0; --slot) {
        const uint32 at = static_cast<uint32>(slot - 1);
        const TerrainSplineSegmentValues& segment = network.segments[SegmentOf(at)];
        const uint32 point = IsStart(at) ? segment.startPoint : segment.endPoint;
        const bool hasPoint = point < pointCount;
        points_[at] = hasPoint ? point : None;
        nexts_[at] = hasPoint ? heads_[point] : None;
        if (hasPoint) {
            heads_[point] = at;
        }
    }

    return Result<void>::Success();
}

uint32 TerrainSplineLinks::First(uint32 point) const noexcept {
    return point < heads_.Size() ? heads_[point] : None;
}

uint32 TerrainSplineLinks::Count(uint32 point) const noexcept {
    uint32 count = 0;
    for (uint32 slot = First(point); slot != None; slot = Next(slot)) {
        ++count;
    }

    return count;
}

Result<void> TerrainSplineLinks::AddConnected(TerrainSplineIndices& chosen) const noexcept {
    Array<bool> isPointChosen(TerrainAllocator());
    Array<bool> isSegmentChosen(TerrainAllocator());
    auto made = ClearSplineFlags(isPointChosen, heads_.Size());
    if (made) {
        made = ClearSplineFlags(isSegmentChosen, points_.Size() / SplineLinkEnds);
    }

    if (!made) {
        return made;
    }

    for (const uint32 point : chosen.points) {
        isPointChosen[point] = true;
    }

    for (const uint32 segment : chosen.segments) {
        isSegmentChosen[segment] = true;
    }

    // 목록이 자라는 동안 뒤까지 본다.
    for (usize index = 0; index < chosen.points.Size(); ++index) {
        for (uint32 slot = First(chosen.points[index]); slot != None; slot = Next(slot)) {
            const uint32 other = FarPoint(slot);
            if (other == None || isPointChosen[other]) {
                continue;
            }

            isPointChosen[other] = true;
            if (made = chosen.points.TryPushBack(other); !made) {
                return made;
            }
        }
    }

    for (usize index = 0; index < chosen.segments.Size(); ++index) {
        const uint32 start = chosen.segments[index] * SplineLinkEnds;
        for (uint32 end = 0; end < SplineLinkEnds; ++end) {
            for (uint32 slot = First(PointOf(start + end)); slot != None; slot = Next(slot)) {
                const uint32 segment = SegmentOf(slot);
                if (isSegmentChosen[segment]) {
                    continue;
                }

                isSegmentChosen[segment] = true;
                if (made = chosen.segments.TryPushBack(segment); !made) {
                    return made;
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
