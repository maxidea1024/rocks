#include "PolyteBoxTree.h"

#include <Core/Algorithms.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_box_tree {

constexpr uint32 LeafItems = 2;

double At(const Vec3d& vector, uint32 axis) noexcept {
    return axis == 0 ? vector.x : axis == 1 ? vector.y : vector.z;
}

// 상자 가운데의 두 배다.
Vec3d CenterSum(const BoxTree::Box& box) noexcept {
    return Vec3d(box.min) + Vec3d(box.max);
}

struct Range {
    uint32 node = 0;
    uint32 first = 0;
    uint32 count = 0;
};

} // namespace polyte_box_tree

} // namespace

Result<void> BoxTree::Build(Span<const Box> boxes) noexcept {
    using namespace polyte_box_tree;
    nodes_.Clear();
    items_.Clear();
    if (boxes.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto total = static_cast<uint32>(boxes.Size());
    Array<Range> ranges(nodes_.GetAllocator());
    if (!items_.TryReserve(total) || !nodes_.TryPushBack(Node{}) ||
        !ranges.TryPushBack(Range{0, 0, total})) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 item = 0; item < total; ++item) {
        (void)items_.TryPushBack(item);
    }

    while (!ranges.IsEmpty()) {
        const Range range = ranges.Last();
        (void)ranges.TryPopBack();
        const Span<uint32> items = items_.View().Slice(range.first, range.count);
        Box bounds = boxes[items[0]];
        Vec3d low = CenterSum(boxes[items[0]]);
        Vec3d high = low;
        for (const uint32 item : items) {
            const Box& box = boxes[item];
            bounds.min =
                Vec3(math::Min(bounds.min.x, box.min.x), math::Min(bounds.min.y, box.min.y),
                     math::Min(bounds.min.z, box.min.z));
            bounds.max =
                Vec3(math::Max(bounds.max.x, box.max.x), math::Max(bounds.max.y, box.max.y),
                     math::Max(bounds.max.z, box.max.z));
            const Vec3d center = CenterSum(box);
            low = Vec3d(math::Min(low.x, center.x), math::Min(low.y, center.y),
                        math::Min(low.z, center.z));
            high = Vec3d(math::Max(high.x, center.x), math::Max(high.y, center.y),
                         math::Max(high.z, center.z));
        }

        nodes_[range.node].box = bounds;
        if (range.count <= LeafItems) {
            nodes_[range.node].first = range.first;
            nodes_[range.node].count = range.count;
            continue;
        }

        // 가운데가 가장 넓게 퍼진 축에서 수를 반으로 가른다.
        const Vec3d spread = high - low;
        const uint32 axis = spread.x >= spread.y && spread.x >= spread.z ? 0
                            : spread.y >= spread.z                       ? 1
                                                                         : 2;
        algo::Sort(items, [boxes, axis](uint32 a, uint32 b) noexcept {
            const double left = At(CenterSum(boxes[a]), axis);
            const double right = At(CenterSum(boxes[b]), axis);
            return left != right ? left < right : a < b;
        });
        const auto child = static_cast<uint32>(nodes_.Size());
        const uint32 half = range.count / 2;
        nodes_[range.node].first = child;
        if (!nodes_.TryPushBack(Node{}) || !nodes_.TryPushBack(Node{}) ||
            !ranges.TryPushBack(Range{child, range.first, half}) ||
            !ranges.TryPushBack(Range{child + 1, range.first + half, range.count - half})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

bool BoxTree::Crosses(const Box& box, const Vec3d& origin, const Vec3d& direction,
                      double limit) noexcept {
    using namespace polyte_box_tree;
    const Vec3d low(box.min);
    const Vec3d high(box.max);
    double enter = 0.0;
    double leave = limit;
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double slope = At(direction, axis);
        const double below = At(low, axis) - At(origin, axis);
        const double above = At(high, axis) - At(origin, axis);
        // 면에 붙은 광선을 놓치지 않게 조금 넓혀 본다.
        const double margin = 1.0e-9 * (math::Abs(At(low, axis)) + math::Abs(At(high, axis)) +
                                        math::Abs(At(origin, axis)));
        if (slope == 0.0) {
            if (below > margin || above < -margin) {
                return false;
            }

            continue;
        }

        const double first = (slope > 0.0 ? below - margin : above + margin) / slope;
        const double last = (slope > 0.0 ? above + margin : below - margin) / slope;
        enter = math::Max(enter, first);
        leave = math::Min(leave, last);
    }

    return enter <= leave;
}

} // namespace rocks::polyte_build
