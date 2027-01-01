#include "PlantBoxTree.h"

namespace rocks::plant {

namespace {

constexpr uint32 BoxesPerLeaf = 4;
// 마디는 상자의 두 배보다 적다. 마디의 번호가 uint32에 든다.
constexpr usize MaxBoxes = usize{1} << 31;
// float로 줄이며 잃는 것보다 넉넉한 여유다(cm, 그리고 좌표에 대한 비율).
constexpr double BoxPadding = 1.0e-3;
constexpr double BoxRelativePadding = 1.0e-6;

double AxisOf(const Vec3d& value, uint32 axis) noexcept {
    return axis == 0 ? value.x : axis == 1 ? value.y : value.z;
}

double PadOf(double value) noexcept {
    return BoxPadding + math::Abs(value) * BoxRelativePadding;
}

Vec3 PaddedMin(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x - PadOf(value.x)),
                static_cast<float>(value.y - PadOf(value.y)),
                static_cast<float>(value.z - PadOf(value.z)));
}

Vec3 PaddedMax(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x + PadOf(value.x)),
                static_cast<float>(value.y + PadOf(value.y)),
                static_cast<float>(value.z + PadOf(value.z)));
}

Vec3d LowerOf(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(math::Min(a.x, b.x), math::Min(a.y, b.y), math::Min(a.z, b.z));
}

Vec3d UpperOf(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(math::Max(a.x, b.x), math::Max(a.y, b.y), math::Max(a.z, b.z));
}

} // namespace

Result<void> PlantBoxTree::Build(Span<const PlantBox> boxes) noexcept {
    nodes_.Clear();
    items_.Clear();
    if (boxes.IsEmpty()) {
        return Result<void>::Success();
    }

    if (boxes.Size() >= MaxBoxes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = items_.TryResize(boxes.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < boxes.Size(); ++index) {
        items_[index] = static_cast<uint32>(index);
    }

    auto split = Split(boxes);
    if (!split) {
        nodes_.Clear();
        items_.Clear();
    }

    return split;
}

Result<void> PlantBoxTree::Split(Span<const PlantBox> boxes) noexcept {
    struct Pending {
        uint32 node = 0;
        uint32 depth = 0;
    };

    if (auto pushed = nodes_.TryPushBack(RangeOf(0, static_cast<uint32>(boxes.Size()))); !pushed) {
        return pushed;
    }

    Pending stack[StackSize];
    uint32 size = 0;
    stack[size++] = Pending{};
    while (size != 0) {
        const Pending task = stack[--size];
        Node node = nodes_[task.node];
        PlantBox whole = boxes[items_[node.first]];
        Vec3d low = (whole.min + whole.max) * 0.5;
        Vec3d high = low;
        for (uint32 index = 1; index < node.count; ++index) {
            const PlantBox& box = boxes[items_[node.first + index]];
            whole.min = LowerOf(whole.min, box.min);
            whole.max = UpperOf(whole.max, box.max);
            const Vec3d center = (box.min + box.max) * 0.5;
            low = LowerOf(low, center);
            high = UpperOf(high, center);
        }

        node.min = PaddedMin(whole.min);
        node.max = PaddedMax(whole.max);
        nodes_[task.node] = node;
        if (node.count <= BoxesPerLeaf) {
            continue;
        }

        // 가운데들이 가장 넓게 퍼진 축의 한가운데에서 나눈다.
        const Vec3d spread = high - low;
        const uint32 axis = spread.x >= spread.y && spread.x >= spread.z ? 0
                            : spread.y >= spread.z                       ? 1
                                                                         : 2;
        const double middle = (AxisOf(low, axis) + AxisOf(high, axis)) * 0.5;
        uint32 front = 0;
        if (task.depth < MaxSpatialDepth) {
            for (uint32 index = 0; index < node.count; ++index) {
                const uint32 item = items_[node.first + index];
                const PlantBox& box = boxes[item];
                if ((AxisOf(box.min, axis) + AxisOf(box.max, axis)) * 0.5 < middle) {
                    items_[node.first + index] = items_[node.first + front];
                    items_[node.first + front] = item;
                    ++front;
                }
            }
        }

        // 가운데가 모두 같으면 어떻게 나눠도 같다.
        if (front == 0 || front == node.count) {
            front = node.count / 2;
        }

        const auto children = static_cast<uint32>(nodes_.Size());
        if (auto pushed = nodes_.TryPushBack(RangeOf(node.first, front)); !pushed) {
            return pushed;
        }

        if (auto pushed = nodes_.TryPushBack(RangeOf(node.first + front, node.count - front));
            !pushed) {
            return pushed;
        }

        nodes_[task.node].first = children;
        nodes_[task.node].count = 0;
        stack[size++] = Pending{children, task.depth + 1};
        stack[size++] = Pending{children + 1, task.depth + 1};
    }

    return Result<void>::Success();
}

double PlantBoxTree::ReachFrom(const Vec3d& origin) const noexcept {
    if (nodes_.IsEmpty()) {
        return 0.0;
    }

    const Vec3d low(nodes_[0].min);
    const Vec3d high(nodes_[0].max);
    const Vec3d far(math::Max(math::Abs(low.x - origin.x), math::Abs(high.x - origin.x)),
                    math::Max(math::Abs(low.y - origin.y), math::Abs(high.y - origin.y)),
                    math::Max(math::Abs(low.z - origin.z), math::Abs(high.z - origin.z)));
    return far.Length() * 1.01 + 1.0;
}

} // namespace rocks::plant
