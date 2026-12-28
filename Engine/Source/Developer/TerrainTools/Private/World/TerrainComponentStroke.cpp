// component 붓이 끌기에서 덮는 칸(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Error.h>
#include <Core/Math/Rect.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TerrainTools/World/TerrainComponentStroke.h>

namespace rocks {

namespace {

// 붓 첫 칸의 가운데 맞춤 나눗수다(TerrainComponentBrushKeys와 같다).
constexpr double StrokeBrushCenterDivisor = 2.0;
// 두 경계 사이의 가운데다.
constexpr double StrokeMiddle = 0.5;
// 경계 둘이 이보다 가까우면(선분 길이에 대한 비율) 칸의 모서리를 지난 것이다. 한 점에서만 닿는
// 칸이라 넣지 않는다.
constexpr double StrokeCorner = 1.0e-9;

// 한 축에서 첫 칸이 firstCell에서 lastCell로 바뀌는 자리(선분 위의 비율)를 더한다. start와 end는 그
// 축의 붓 첫 칸 좌표(칸 단위, 내림하기 전)다.
Result<void> StrokeAddCrossings(double start, double end, int32 firstCell, int32 lastCell,
                                Array<double>& crossings) noexcept {
    const int32 low = firstCell < lastCell ? firstCell : lastCell;
    const int32 high = firstCell < lastCell ? lastCell : firstCell;
    for (int32 cell = low; cell < high; ++cell) {
        // 칸 cell과 cell + 1의 경계다. 칸이 다르므로 start와 end도 다르다.
        const double at = (static_cast<double>(cell) + 1.0 - start) / (end - start);
        if (auto added = crossings.TryPushBack(at); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 붓 칸 rect에서 앞 자리의 칸 previous에 없던 것을 keys에 더한다.
Result<void> StrokeAddCells(const IntRect& rect, const IntRect& previous, HashSet<uint64>& seen,
                            Array<IntVec2>& keys) noexcept {
    for (int32 y = rect.min.y; y < rect.max.y; ++y) {
        for (int32 x = rect.min.x; x < rect.max.x; ++x) {
            const bool wasCovered = x >= previous.min.x && x < previous.max.x &&
                                    y >= previous.min.y && y < previous.max.y;
            const IntVec2 key{x, y};
            if (wasCovered || seen.Contains(TerrainComponentKeys::Pack(key))) {
                continue;
            }

            if (auto marked = seen.Add(TerrainComponentKeys::Pack(key)); !marked) {
                return Result<void>::Failure(marked.Error());
            }

            if (auto added = keys.TryPushBack(key); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> TerrainComponentStrokeKeys(const Vec2d& from, const Vec2d& to,
                                        int32 componentSizeQuads, int32 size,
                                        Array<IntVec2>& keys) noexcept {
    keys.Clear();
    const IntRect first = TerrainComponentBrushKeys(from, componentSizeQuads, size);
    const IntRect last = TerrainComponentBrushKeys(to, componentSizeQuads, size);
    if (first == IntRect{} || last == IntRect{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int64 across = static_cast<int64>(last.min.x) - first.min.x;
    const int64 down = static_cast<int64>(last.min.y) - first.min.y;
    const int64 count = (across < 0 ? -across : across) + (down < 0 ? -down : down);
    if (count > TerrainComponentStrokeMaxCrossings) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double quads = static_cast<double>(componentSizeQuads);
    const double offset = static_cast<double>(size - 1) / StrokeBrushCenterDivisor;
    Array<double> crossings(TerrainAllocator());
    HashSet<uint64> seen(TerrainAllocator());
    auto walked = [&]() noexcept -> Result<void> {
        if (auto reserved = crossings.TryReserve(static_cast<usize>(count)); !reserved) {
            return reserved;
        }

        if (auto added = StrokeAddCrossings(from.x / quads - offset, to.x / quads - offset,
                                            first.min.x, last.min.x, crossings);
            !added) {
            return added;
        }

        if (auto added = StrokeAddCrossings(from.y / quads - offset, to.y / quads - offset,
                                            first.min.y, last.min.y, crossings);
            !added) {
            return added;
        }

        algo::Sort(crossings.View(),
                   [](double left, double right) noexcept { return left < right; });
        if (auto added = StrokeAddCells(first, IntRect{}, seen, keys); !added) {
            return added;
        }

        IntRect previous = first;
        for (usize index = 0; index + 1 < crossings.Size(); ++index) {
            if (crossings[index + 1] - crossings[index] < StrokeCorner) {
                continue;
            }

            const double at = (crossings[index] + crossings[index + 1]) * StrokeMiddle;
            const Vec2d position{from.x + (to.x - from.x) * at, from.y + (to.y - from.y) * at};
            const IntRect covered = TerrainComponentBrushKeys(position, componentSizeQuads, size);
            if (auto added = StrokeAddCells(covered, previous, seen, keys); !added) {
                return added;
            }

            previous = covered;
        }

        return StrokeAddCells(last, previous, seen, keys);
    }();
    if (!walked) {
        keys.Clear();
    }

    return walked;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
