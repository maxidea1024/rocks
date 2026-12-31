#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPoseWatches.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace animation_graph_pose_watches {

// 색상환을 황금비로 나눠 이웃한 것끼리 멀리 떨어진 색을 준다. 같은 차례면 늘 같은 색이다.
constexpr double GoldenRatioStep = 0.6180339887498949;
constexpr float HueDegrees = 360.0f;
constexpr float ColorSaturation = 0.75f;
constexpr float ColorValue = 1.0f;

LinearColor ColorAt(uint32 index) noexcept {
    const double turns = static_cast<double>(index) * GoldenRatioStep;
    const double part = turns - static_cast<double>(static_cast<uint64>(turns));
    return LinearColor{static_cast<float>(part) * HueDegrees, ColorSaturation, ColorValue, 1.0f}
        .HSVToLinearRGB();
}

bool ContainsNode(Span<const Guid> nodes, Guid node) noexcept {
    for (const Guid& item : nodes) {
        if (item == node) {
            return true;
        }
    }

    return false;
}

} // namespace animation_graph_pose_watches

usize AnimationGraphPoseWatches::IndexOf(Guid node) const noexcept {
    usize index = 0;
    while (index < items_.Size() && !(items_[index].node == node)) {
        ++index;
    }

    return index;
}

const AnimationGraphPoseWatch* AnimationGraphPoseWatches::Find(Guid node) const noexcept {
    const usize index = IndexOf(node);
    return index < items_.Size() ? &items_[index] : nullptr;
}

Result<void> AnimationGraphPoseWatches::Reserve(usize added) noexcept {
    return items_.TryReserve(items_.Size() + added);
}

void AnimationGraphPoseWatches::Append(Guid node, bool isTemporary) noexcept {
    // 자리를 잡아 두었으므로 실패하지 않는다.
    (void)items_.TryPushBack(
        AnimationGraphPoseWatch{.node = node,
                                .color = animation_graph_pose_watches::ColorAt(colorCount_++),
                                .order = nextOrder_++,
                                .isTemporary = isTemporary});
    ++revision_;
}

void AnimationGraphPoseWatches::RemoveAt(usize index) noexcept {
    (void)items_.TryRemoveAt(index);
    ++revision_;
}

void AnimationGraphPoseWatches::MoveToEnd(usize index) noexcept {
    AnimationGraphPoseWatch moved = items_[index];
    moved.order = nextOrder_++;
    for (usize next = index + 1; next < items_.Size(); ++next) {
        items_[next - 1] = items_[next];
    }

    items_[items_.Size() - 1] = moved;
    ++revision_;
}

Result<void> AnimationGraphPoseWatches::Toggle(Span<const Guid> nodes,
                                               bool followsSelection) noexcept {
    if (auto reserved = Reserve(nodes.Size()); !reserved) {
        return reserved;
    }

    for (const Guid& node : nodes) {
        const usize index = IndexOf(node);
        if (index == items_.Size()) {
            Append(node, false);
            continue;
        }

        if (!items_[index].isTemporary && !followsSelection) {
            RemoveAt(index);
            continue;
        }

        items_[index].isTemporary = !items_[index].isTemporary;
        MoveToEnd(index);
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphPoseWatches::Follow(Span<const Guid> selected) noexcept {
    if (auto reserved = Reserve(selected.Size()); !reserved) {
        return reserved;
    }

    for (usize index = items_.Size(); index > 0; --index) {
        const AnimationGraphPoseWatch& item = items_[index - 1];
        if (item.isTemporary && !animation_graph_pose_watches::ContainsNode(selected, item.node)) {
            RemoveAt(index - 1);
        }
    }

    for (const Guid& node : selected) {
        if (Find(node) == nullptr) {
            Append(node, true);
        }
    }

    return Result<void>::Success();
}

void AnimationGraphPoseWatches::DropTemporary() noexcept {
    for (usize index = items_.Size(); index > 0; --index) {
        if (items_[index - 1].isTemporary) {
            RemoveAt(index - 1);
        }
    }
}

void AnimationGraphPoseWatches::Remove(Span<const Guid> nodes) noexcept {
    for (const Guid& node : nodes) {
        if (const usize index = IndexOf(node); index < items_.Size()) {
            RemoveAt(index);
        }
    }
}

void AnimationGraphPoseWatches::SetVisible(Guid node, bool isVisible) noexcept {
    const usize index = IndexOf(node);
    if (index < items_.Size() && items_[index].isVisible != isVisible) {
        items_[index].isVisible = isVisible;
        ++revision_;
    }
}

void AnimationGraphPoseWatches::SetColor(Guid node, LinearColor color) noexcept {
    color.a = 1.0f;
    const usize index = IndexOf(node);
    if (index < items_.Size() && !(items_[index].color == color)) {
        items_[index].color = color;
        ++revision_;
    }
}

void AnimationGraphPoseWatches::SetPresent(Guid node, bool isPresent) noexcept {
    const usize index = IndexOf(node);
    if (index < items_.Size() && items_[index].isPresent != isPresent) {
        items_[index].isPresent = isPresent;
        ++revision_;
    }
}

void AnimationGraphPoseWatches::Clear() noexcept {
    if (!items_.IsEmpty()) {
        items_.Clear();
        ++revision_;
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
