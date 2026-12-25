#include "GraphGestureRules.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::editor {

namespace {

// UE FMath::RoundToFloat(float)은 Floor(x + 0.5)다(0.5 경계는 위로 — math::Round와 음수에서
// 다르다).
float RoundHalfUp(float value) noexcept {
    return math::Floor(value + 0.5f);
}

// 한 축의 가장자리 자동 pan 양이다(앞 가장자리를 먼저 본다 — UE 511–518행).
float EdgePanAxis(float local, float size) noexcept {
    if (local <= GraphEdgePanZone) {
        return math::Max(-GraphEdgePanMax, -GraphEdgePanCoefficient *
                                               platform::PlatformMath::Pow(GraphEdgePanZone - local,
                                                                           GraphEdgePanPower));
    }

    if (local >= size - GraphEdgePanZone) {
        return math::Min(
            GraphEdgePanMax,
            GraphEdgePanCoefficient *
                platform::PlatformMath::Pow(local - size + GraphEdgePanZone, GraphEdgePanPower));
    }

    return 0.0f;
}

Result<void> AddNode(OrderedSet<Guid>& selection, Guid node) noexcept {
    auto added = selection.Add(Guid(node));
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> SelectOnly(OrderedSet<Guid>& selection, Guid node) noexcept {
    // 할당 실패면 selection을 그대로 두도록 새 집합에 먼저 만든다.
    OrderedSet<Guid> single(selection.GetAllocator());
    if (auto added = AddNode(single, node); !added) {
        return added;
    }

    selection = static_cast<OrderedSet<Guid>&&>(single);
    return Result<void>::Success();
}

} // namespace

GraphMarqueeMode MarqueeModeFor(const GraphPointerModifiers& modifiers) noexcept {
    if (modifiers.control) {
        return GraphMarqueeMode::Invert;
    }

    if (modifiers.shift) {
        return GraphMarqueeMode::Add;
    }

    if (modifiers.alt) {
        return GraphMarqueeMode::Remove;
    }

    return GraphMarqueeMode::Replace;
}

Result<void> ApplyNodeClick(OrderedSet<Guid>& selection, Guid node,
                            const GraphPointerModifiers& modifiers) noexcept {
    if (modifiers.shift) {
        return AddNode(selection, node);
    }

    if (modifiers.control) {
        if (selection.Contains(node)) {
            (void)selection.Erase(node);
            return Result<void>::Success();
        }

        return AddNode(selection, node);
    }

    return SelectOnly(selection, node);
}

Result<void> ApplyNodeDragStart(OrderedSet<Guid>& selection, Guid node,
                                const GraphPointerModifiers& modifiers) noexcept {
    if (selection.Contains(node)) {
        return Result<void>::Success();
    }

    if (modifiers.control || modifiers.shift) {
        return AddNode(selection, node);
    }

    return SelectOnly(selection, node);
}

Result<void> ApplyMarquee(const OrderedSet<Guid>& current, const OrderedSet<Guid>& affected,
                          GraphMarqueeMode mode, OrderedSet<Guid>& out) noexcept {
    out.Clear();
    Result<void> failed = Result<void>::Success();
    const auto add = [&out, &failed](const Guid& node) noexcept {
        if (failed) {
            failed = AddNode(out, node);
        }
    };

    switch (mode) {
    case GraphMarqueeMode::Replace:
        affected.ForEach(add);
        break;
    case GraphMarqueeMode::Add:
        current.ForEach(add);
        affected.ForEach(add);
        break;
    case GraphMarqueeMode::Remove:
        current.ForEach([&](const Guid& node) noexcept {
            if (!affected.Contains(node)) {
                add(node);
            }
        });
        break;
    case GraphMarqueeMode::Invert:
        current.ForEach([&](const Guid& node) noexcept {
            if (!affected.Contains(node)) {
                add(node);
            }
        });
        affected.ForEach([&](const Guid& node) noexcept {
            if (!current.Contains(node)) {
                add(node);
            }
        });
        break;
    }

    return failed;
}

Result<void> CopySelectionSet(const OrderedSet<Guid>& from, OrderedSet<Guid>& to) noexcept {
    to.Clear();
    for (const Guid& id : from) {
        if (auto added = AddNode(to, id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool SameSelection(const OrderedSet<Guid>& left, const OrderedSet<Guid>& right) noexcept {
    if (left.Count() != right.Count()) {
        return false;
    }

    bool same = true;
    left.ForEach([&](const Guid& node) noexcept { same = same && right.Contains(node); });
    return same;
}

Vec2 ComputeGraphEdgePan(Vec2 local, Vec2 size) noexcept {
    return {EdgePanAxis(local.x, size.x), EdgePanAxis(local.y, size.y)};
}

Vec2 SnapToGraphGrid(Vec2 point) noexcept {
    return {GraphSnapGridSize * RoundHalfUp(point.x / GraphSnapGridSize),
            GraphSnapGridSize * RoundHalfUp(point.y / GraphSnapGridSize)};
}

} // namespace rocks::editor
