#include "PolyteBoxPartition.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_box_partition {

// 아직 가르지 않은 구간이다. parts는 이 구간이 쓸 수 있는 묶음 수다.
struct Range {
    uint32 first = 0;
    uint32 count = 0;
    uint32 parts = 0;
};

struct Bounds {
    Vec3d min{};
    Vec3d max{};
    bool empty = true;

    void Add(const PartitionBox& box) noexcept {
        const Vec3d low(box.min);
        const Vec3d high(box.max);
        min = empty ? low
                    : Vec3d(math::Min(min.x, low.x), math::Min(min.y, low.y),
                            math::Min(min.z, low.z));
        max = empty ? high
                    : Vec3d(math::Max(max.x, high.x), math::Max(max.y, high.y),
                            math::Max(max.z, high.z));
        empty = false;
    }

    double Area() const noexcept {
        const Vec3d size = max - min;
        return size.x * size.y + size.y * size.z + size.z * size.x;
    }
};

double CenterOf(const PartitionBox& box, uint32 axis) noexcept {
    const Vec3d sum = Vec3d(box.min) + Vec3d(box.max);
    return axis == 0 ? sum.x : axis == 1 ? sum.y : sum.z;
}

struct Split {
    uint32 left = 0;
    uint32 axis = 0;
    uint32 leftParts = 0;
    double cost = 0.0;
};

class Partitioner {
public:
    Partitioner(Span<const PartitionBox> boxes, const BoxPartitionLimits& limits,
                BoxPartition& out) noexcept
        : boxes_(boxes), limits_(limits), out_(out), rightAreas_(out.items.GetAllocator()),
          ranges_(out.items.GetAllocator()) {
    }

    Result<bool> Run() noexcept {
        const auto count = static_cast<uint32>(boxes_.Size());
        out_.items.Clear();
        out_.starts.Clear();
        if (!out_.items.TryReserve(count) || !rightAreas_.TryResize(count) ||
            !out_.starts.TryPushBack(0) ||
            !ranges_.TryPushBack(Range{0, count, limits_.maxParts})) {
            return OutOfMemory();
        }

        for (uint32 item = 0; item < count; ++item) {
            (void)out_.items.TryPushBack(item);
        }

        // 왼쪽을 먼저 끝내므로 묶음의 시작 자리가 차례로 쌓인다.
        while (!ranges_.IsEmpty()) {
            const Range range = ranges_.Last();
            (void)ranges_.TryPopBack();
            if (range.count == 0) {
                continue;
            }

            if (range.count <= limits_.maxItems && Weight(range) <= limits_.maxWeight) {
                algo::Sort(Items(range));
                if (!out_.starts.TryPushBack(range.first + range.count)) {
                    return OutOfMemory();
                }

                continue;
            }

            Split best;
            if (!FindSplit(range, best)) {
                return Result<bool>::Success(false);
            }

            SortAxis(range, best.axis);
            const Range left{range.first, best.left, best.leftParts};
            const Range right{range.first + best.left, range.count - best.left,
                              range.parts - best.leftParts};
            if (!ranges_.TryPushBack(right) || !ranges_.TryPushBack(left)) {
                return OutOfMemory();
            }
        }

        return Result<bool>::Success(true);
    }

private:
    static Result<bool> OutOfMemory() noexcept {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    Span<uint32> Items(const Range& range) noexcept {
        return out_.items.View().Slice(range.first, range.count);
    }

    uint64 Weight(const Range& range) noexcept {
        uint64 weight = 0;
        for (const uint32 item : Items(range)) {
            weight += boxes_[item].weight;
        }

        return weight;
    }

    // 자리가 같으면 번호로 가르므로 차례가 늘 하나다.
    void SortAxis(const Range& range, uint32 axis) noexcept {
        algo::Sort(Items(range), [this, axis](uint32 a, uint32 b) noexcept {
            const double left = CenterOf(boxes_[a], axis);
            const double right = CenterOf(boxes_[b], axis);
            return left != right ? left < right : a < b;
        });
    }

    // 이만큼을 담는 데 적어도 드는 묶음 수다.
    uint64 PartsFor(uint64 items, uint64 weight) const noexcept {
        const uint64 byItems = (items + limits_.maxItems - 1) / limits_.maxItems;
        const uint64 byWeight = (weight + limits_.maxWeight - 1) / limits_.maxWeight;
        return math::Max(byItems, byWeight);
    }

    bool FindSplit(const Range& range, Split& best) noexcept {
        const uint64 total = Weight(range);
        bool found = false;
        for (uint32 axis = 0; axis < 3; ++axis) {
            SortAxis(range, axis);
            const Span<const uint32> items = Items(range);
            Bounds right;
            for (uint32 at = range.count - 1; at != 0; --at) {
                right.Add(boxes_[items[at]]);
                rightAreas_[at] = right.Area();
            }

            Bounds left;
            uint64 weight = 0;
            for (uint32 at = 1; at < range.count; ++at) {
                left.Add(boxes_[items[at - 1]]);
                weight += boxes_[items[at - 1]].weight;
                const uint32 rest = range.count - at;
                if (at < limits_.minItems || rest < limits_.minItems ||
                    weight < limits_.minWeight || total - weight < limits_.minWeight) {
                    continue;
                }

                const uint64 leftParts = PartsFor(at, weight);
                const uint64 rightParts = PartsFor(rest, total - weight);
                if (leftParts + rightParts > range.parts) {
                    continue;
                }

                const double cost = left.Area() * at + rightAreas_[at] * rest;
                if (!found || cost < best.cost) {
                    found = true;
                    best.left = at;
                    best.axis = axis;
                    best.cost = cost;
                    // 남는 몫은 원소 수의 비로 나눈다. 한쪽이 무게 때문에 더 쓸 수 있다.
                    const uint64 share = static_cast<uint64>(range.parts) * at / range.count;
                    best.leftParts = static_cast<uint32>(
                        math::Min(math::Max(share, leftParts), range.parts - rightParts));
                }
            }
        }

        return found;
    }

    Span<const PartitionBox> boxes_;
    const BoxPartitionLimits& limits_;
    BoxPartition& out_;
    // 자리 i부터 끝까지를 감싼 상자의 넓이다.
    Array<double> rightAreas_;
    Array<Range> ranges_;
};

} // namespace polyte_box_partition

} // namespace

Result<bool> PartitionBoxes(Span<const PartitionBox> boxes, const BoxPartitionLimits& limits,
                            BoxPartition& out) noexcept {
    return polyte_box_partition::Partitioner(boxes, limits, out).Run();
}

} // namespace rocks::polyte_build
