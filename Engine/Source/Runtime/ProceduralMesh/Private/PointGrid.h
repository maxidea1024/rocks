#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks::detail {

// 가까운 점을 찾는 격자 해시다. 점은 넣은 차례가 번호다. 찾기는 거리 radius 안일 수 있는 점을 모두
// 방문하고, 정확한 거리는 부르는 쪽이 잰다.
//
// 사용 예:
//   PointGrid grid(allocator, 0.01);
//   if (auto reserved = grid.TryReserve(points.Size()); !reserved) { return reserved; }
//   if (auto added = grid.TryAdd(point); !added) { return added; }
//   grid.VisitNear(point, [&](uint32 index) noexcept { ... });
class PointGrid {
public:
    PointGrid(Allocator& allocator, double radius) noexcept
        : radius_(radius * RadiusMargin), cellSize_(radius * CellsPerRadius), first_(allocator),
          next_(allocator) {
    }

    Result<void> TryReserve(usize count) noexcept {
        if (auto reserved = first_.Reserve(count); !reserved) {
            return reserved;
        }
        return next_.TryReserve(count);
    }

    // 점의 번호는 지금까지 넣은 수다. 실패하면 격자는 그대로다.
    Result<void> TryAdd(const Vec3d& point) noexcept {
        const auto index = static_cast<uint32>(next_.Size());
        if (auto pushed = next_.TryPushBack(NoPoint); !pushed) {
            return pushed;
        }

        auto found = first_.FindOrAdd(CellOf(point), index);
        if (!found) {
            (void)next_.TryPopBack();
            return Result<void>::Failure(found.Error());
        }

        if (found.Value().outcome == InsertOutcome::AlreadyPresent) {
            next_[index] = *found.Value().value;
            *found.Value().value = index;
        }
        return Result<void>::Success();
    }

    template <typename Visitor>
    void VisitNear(const Vec3d& point, Visitor&& visitor) const noexcept {
        const Vec3d reach = Vec3d::Splat(radius_);
        const Cell low = CellOf(point - reach);
        const Cell high = CellOf(point + reach);
        for (int64 x = low.x; x <= high.x; ++x) {
            for (int64 y = low.y; y <= high.y; ++y) {
                for (int64 z = low.z; z <= high.z; ++z) {
                    const uint32* first = first_.Find(Cell{x, y, z});
                    for (uint32 at = first != nullptr ? *first : NoPoint; at != NoPoint;
                         at = next_[at]) {
                        visitor(at);
                    }
                }
            }
        }
    }

private:
    struct Cell {
        int64 x;
        int64 y;
        int64 z;

        friend constexpr bool operator==(const Cell&, const Cell&) noexcept = default;
    };

    struct CellHash {
        uint64 operator()(const Cell& cell) const noexcept {
            return HashCombine(
                HashCombine(MixHash(static_cast<uint64>(cell.x)), static_cast<uint64>(cell.y)),
                static_cast<uint64>(cell.z));
        }
    };

    static constexpr uint32 NoPoint = NumericLimits<uint32>::Max();
    // 칸을 반지름보다 크게 잡아 한 번에 보는 칸을 줄인다(축마다 하나나 둘).
    static constexpr double CellsPerRadius = 4.0;
    // 칸 번호를 구할 때의 반올림으로 경계의 점을 놓치지 않게 한다.
    static constexpr double RadiusMargin = 1.001;
    // int64로 바꿀 수 있는 범위다. 아주 먼 점은 가장자리 칸에 모인다(거리는 부르는 쪽이 잰다).
    static constexpr double CellLimit = 4.0e18;

    int64 CellIndex(double value) const noexcept {
        return static_cast<int64>(
            math::Clamp(math::Floor(value / cellSize_), -CellLimit, CellLimit));
    }

    Cell CellOf(const Vec3d& point) const noexcept {
        return Cell{CellIndex(point.x), CellIndex(point.y), CellIndex(point.z)};
    }

    double radius_;
    double cellSize_;
    HashMap<Cell, uint32, CellHash> first_;
    Array<uint32> next_;
};

} // namespace rocks::detail
