#include "GraphCommentArrange.h"

#include "GraphGestureRules.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

// member가 아직 어디에도 속하지 않았으면 leader를 따르게 한다.
Result<void> FollowComment(GraphArrangeGroups& groups, Guid member, Guid leader) noexcept {
    if (groups.followers.Contains(member)) {
        return Result<void>::Success();
    }

    auto inserted = groups.followers.Insert(Guid(member), Guid(leader));
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

// chosen 안에서 한 번 나눈다(한 주석만 남는 경우는 부르는 쪽이 다룬다).
Result<void> GroupOnce(Span<const GraphBoxItem> nodes, Span<const GraphBoxItem> comments,
                       Span<const usize> order, const OrderedSet<Guid>& selectedNodes,
                       const OrderedSet<Guid>& chosen, GraphArrangeGroups& out) noexcept {
    Allocator& allocator = chosen.GetAllocator();
    out.nodes.Clear();
    out.comments.Clear();
    out.followers.Clear();
    OrderedSet<Guid> leaders(allocator);
    for (const usize index : order) {
        const Guid comment = comments[index].id;
        if (!chosen.Contains(comment) || out.followers.Contains(comment)) {
            continue;
        }

        if (auto added = leaders.Add(Guid(comment)); !added) {
            return Result<void>::Failure(added.Error());
        }

        OrderedSet<Guid> root(allocator);
        if (auto added = root.Add(Guid(comment)); !added) {
            return Result<void>::Failure(added.Error());
        }

        OrderedSet<Guid> heldNodes(allocator);
        OrderedSet<Guid> heldComments(allocator);
        if (auto collected =
                CollectGraphCommentContents(nodes, comments, root, heldNodes, heldComments);
            !collected) {
            return collected;
        }

        for (const Guid& node : heldNodes) {
            if (auto followed = FollowComment(out, node, comment); !followed) {
                return followed;
            }
        }

        for (const Guid& held : heldComments) {
            // 같은 크기로 겹친 주석은 서로를 담는다. 먼저 정한 쪽이 데리고 간다.
            if (leaders.Contains(held)) {
                continue;
            }

            if (auto followed = FollowComment(out, held, comment); !followed) {
                return followed;
            }
        }
    }

    for (const GraphBoxItem& comment : comments) {
        if (!leaders.Contains(comment.id)) {
            continue;
        }

        if (auto pushed = out.comments.TryPushBack(Guid(comment.id)); !pushed) {
            return pushed;
        }
    }

    for (const Guid& node : selectedNodes) {
        if (out.followers.Contains(node)) {
            continue;
        }

        if (auto pushed = out.nodes.TryPushBack(Guid(node)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// chosen 가운데 따라가는 것이 있는지다.
bool AnyFollows(const OrderedSet<Guid>& chosen, const GraphArrangeGroups& groups) noexcept {
    for (const Guid& id : chosen) {
        if (groups.followers.Contains(id)) {
            return true;
        }
    }

    return false;
}

// 담은 것들을 감싼 상자다(배치 전과 후).
struct HeldBounds {
    Box2<float> before;
    Box2<float> after;
    bool any = false;
    bool moved = false;

    void Add(const Box2<float>& from, const Box2<float>& to) noexcept {
        moved = moved || !(from.min == to.min && from.max == to.max);
        before = any ? Union(before, from) : from;
        after = any ? Union(after, to) : to;
        any = true;
    }

    static Box2<float> Union(const Box2<float>& left, const Box2<float>& right) noexcept {
        return Box2<float>(
            {math::Min(left.min.x, right.min.x), math::Min(left.min.y, right.min.y)},
            {math::Max(left.max.x, right.max.x), math::Max(left.max.y, right.max.y)});
    }
};

} // namespace

Result<void> GroupGraphArrangeItems(Span<const GraphBoxItem> nodes,
                                    Span<const GraphBoxItem> comments,
                                    const OrderedSet<Guid>& selectedNodes,
                                    const OrderedSet<Guid>& selectedComments,
                                    GraphArrangeGroups& out) noexcept {
    Allocator& allocator = selectedComments.GetAllocator();
    Array<usize> order(allocator);
    if (auto sorted = SortGraphCommentsForPaint(comments, order); !sorted) {
        return sorted;
    }

    OrderedSet<Guid> chosen(allocator);
    if (auto copied = CopySelectionSet(selectedComments, chosen); !copied) {
        return copied;
    }

    while (true) {
        if (auto grouped = GroupOnce(nodes, comments, order.View(), selectedNodes, chosen, out);
            !grouped) {
            return grouped;
        }

        // 모두 한 주석을 따라가면 그 주석을 빼고 다시 나눈다. 한 번에 하나씩 줄어 끝난다.
        const bool single = out.nodes.IsEmpty() && out.comments.Size() == 1;
        if (!single || !(AnyFollows(selectedNodes, out) || AnyFollows(chosen, out))) {
            return Result<void>::Success();
        }

        (void)chosen.Erase(Guid(out.comments[0]));
    }
}

Result<void> RefitGraphComments(Span<const GraphBoxItem> before, Span<const GraphBoxItem> after,
                                Span<const GraphBoxItem> comments,
                                Array<GraphBoxItem>& out) noexcept {
    out.Clear();
    if (before.Size() != after.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.GetAllocator();
    Array<usize> order(allocator);
    if (auto sorted = SortGraphCommentsForPaint(comments, order); !sorted) {
        return sorted;
    }

    // 주석마다 노드를 담은 상자의 배치 후 모습이다(담지 않았으면 any가 거짓).
    Array<HeldBounds> fitted(allocator);
    if (auto sized = fitted.TryResize(comments.Size()); !sized) {
        return sized;
    }

    // 작은 것(안쪽)부터다.
    for (usize step = order.Size(); step > 0; --step) {
        const usize index = order[step - 1];
        const Box2<float>& box = comments[index].box;
        HeldBounds held;
        for (usize node = 0; node < before.Size(); ++node) {
            if (GraphCommentHolds(box, before[node].box)) {
                held.Add(before[node].box, after[node].box);
            }
        }

        for (usize inner = 0; inner < comments.Size(); ++inner) {
            if (inner != index && fitted[inner].any &&
                GraphCommentHolds(box, comments[inner].box)) {
                held.Add(comments[inner].box, fitted[inner].after);
            }
        }

        if (!held.any) {
            continue;
        }

        HeldBounds& result = fitted[index];
        result.any = true;
        result.moved = held.moved;
        result.before = box;
        // 움직인 것이 없으면 셈의 반올림도 거치지 않는다.
        result.after = held.moved ? Box2<float>(held.after.min - (held.before.min - box.min),
                                                held.after.max + (box.max - held.before.max))
                                  : box;
    }

    for (usize index = 0; index < comments.Size(); ++index) {
        const Box2<float>& box = fitted[index].after;
        if (!fitted[index].moved ||
            (box.min == comments[index].box.min && box.max == comments[index].box.max)) {
            continue;
        }

        GraphBoxItem changed = comments[index];
        changed.box = box;
        if (auto pushed = out.TryPushBack(changed); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
