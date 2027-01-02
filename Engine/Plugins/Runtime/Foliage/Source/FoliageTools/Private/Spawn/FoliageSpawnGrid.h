#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>

namespace rocks {

// 크기가 크게 다른 원들에서 가까운 것을 찾는 격자다(Docs/Design/Foliage 13.3절의 이웃 찾기). 층마다
// 칸의 크기가 두 배이고, 원은 지름이 드는 가장 고운 층에서 중심의 칸 하나에만 든다. 그래서 풀 1
// cm와 나무 10 m가 섞여도 한 칸에 몰리지 않는다.
//
// 원의 번호는 부르는 쪽의 것이다. 번호마다 줄 하나를 쓰므로 0부터 빽빽해야 한다.
//
// 사용 예:
//   FoliageSpawnGrid grid;
//   grid.Reset(tileSize / 1024.0);
//   auto added = grid.Add(0, place, radius);
//   grid.ForEachNear(place, radius, [&](uint32 item) { ...; return true; });
class FoliageSpawnGrid {
public:
    // 모두 비우고 가장 고운 층의 칸 크기(cm, 0보다 크다)를 정한다.
    void Reset(double finestCell) noexcept;

    // 원을 넣는다. 오류: 할당 실패.
    Result<void> Add(uint32 item, const Vec2d& place, double radius) noexcept;

    // 넣은 원을 뺀다. 없는 번호면 아무 일도 하지 않는다.
    void Remove(uint32 item) noexcept;

    // place에서 radius 안에 닿을 수 있는 원마다 visit(번호)를 부른다. 실제로 닿는지는 부르는 쪽이
    // 잰다. visit이 false를 돌려주면 멈추고 false를 돌려준다. 차례는 정해져 있지 않다. 도는 동안
    // 격자를 바꾸지 않는다.
    template <typename Visit>
    bool ForEachNear(const Vec2d& place, double radius, Visit&& visit) const noexcept {
        for (uint32 level = 0; level < LevelCount; ++level) {
            if (levelItems_[level] == 0) {
                continue;
            }

            const double cell = CellSize(level);
            const double reach = radius + cell * 0.5;
            const int64 firstX = CellOf(place.x - reach, cell);
            const int64 firstY = CellOf(place.y - reach, cell);
            const int64 lastX = CellOf(place.x + reach, cell);
            const int64 lastY = CellOf(place.y + reach, cell);

            // 칸이 원보다 많으면 원을 모두 본다.
            const double cells =
                static_cast<double>(lastX - firstX + 1) * static_cast<double>(lastY - firstY + 1);
            if (cells > static_cast<double>(entries_.Size())) {
                for (usize item = 0; item < entries_.Size(); ++item) {
                    const Entry& entry = entries_[item];
                    if (entry.level == level && entry.x >= firstX && entry.x <= lastX &&
                        entry.y >= firstY && entry.y <= lastY &&
                        !visit(static_cast<uint32>(item))) {
                        return false;
                    }
                }

                continue;
            }

            for (int64 y = firstY; y <= lastY; ++y) {
                for (int64 x = firstX; x <= lastX; ++x) {
                    uint32 item = heads_[BucketOf(level, x, y)];
                    while (item != None) {
                        const Entry& entry = entries_[item];
                        if (entry.level == level && entry.x == x && entry.y == y && !visit(item)) {
                            return false;
                        }

                        item = entry.next;
                    }
                }
            }
        }

        return true;
    }

private:
    static constexpr uint32 None = NumericLimits<uint32>::Max();
    static constexpr uint32 LevelCount = 32;
    static constexpr usize FirstBuckets = 1024;

    // 원 하나의 칸이다. 들어 있지 않으면 level이 None이다.
    struct Entry {
        int64 x = 0;
        int64 y = 0;
        uint32 level = None;
        uint32 next = None;
    };

    double CellSize(uint32 level) const noexcept {
        return finestCell_ * static_cast<double>(uint64{1} << level);
    }

    static int64 CellOf(double value, double cell) noexcept {
        return static_cast<int64>(math::Floor(value / cell));
    }

    ROCKS_FOLIAGETOOLS_API usize BucketOf(uint32 level, int64 x, int64 y) const noexcept;
    Result<void> Rehash(usize buckets) noexcept;

    double finestCell_ = 1.0;
    usize levelItems_[LevelCount] = {};
    usize items_ = 0;
    Array<Entry> entries_{FoliageAllocator()};
    // 칸의 해시마다 첫 원의 번호다. 크기는 2의 거듭제곱이다.
    Array<uint32> heads_{FoliageAllocator()};
};

} // namespace rocks
