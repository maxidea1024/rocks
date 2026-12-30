#include "GraphCommentRules.h"

#include "GraphGestureRules.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

// 밝은 글자(UE 주석 제목 색 218/255)와 어두운 글자다.
constexpr LinearColor CommentLightText{0.8549f, 0.8549f, 0.8549f, 1.0f};
constexpr LinearColor CommentDarkText{0.0103f, 0.0103f, 0.0103f, 1.0f};
// 글자색을 바꾸는 바탕 밝기다(sRGB 0.5에 가까운 선형 값 — 눈에 보이는 중간 회색).
constexpr float CommentTextLuminance = 0.2140f;

float CommentArea(const Box2<float>& box) noexcept {
    const Vec2 size = box.Size();
    return math::Max(size.x, 0.0f) * math::Max(size.y, 0.0f);
}

float FloorToGrid(float value) noexcept {
    return math::Floor(value / GraphSnapGridSize) * GraphSnapGridSize;
}

float CeilToGrid(float value) noexcept {
    return -FloorToGrid(-value);
}

// 끄는 변 하나의 새 길이다. moving은 변이 길이를 늘리는 방향으로 움직인 거리다.
float ResizedLength(float length, float moving) noexcept {
    return math::Max(math::Round((length + moving) / GraphSnapGridSize) * GraphSnapGridSize,
                     GraphCommentMinSize);
}

Result<bool> AddOnce(OrderedSet<Guid>& set, Guid id) noexcept {
    if (set.Contains(id)) {
        return Result<bool>::Success(false);
    }

    if (auto added = set.Add(Guid(id)); !added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace

GraphCommentZone FindGraphCommentZone(Vec2 size, float titleHeight, float zoom,
                                      Vec2 local) noexcept {
    if (local.x < 0.0f || local.y < 0.0f || local.x >= size.x || local.y >= size.y) {
        return GraphCommentZone::None;
    }

    const float edge = zoom > 0.0f && zoom < 1.0f ? GraphCommentEdge / zoom : GraphCommentEdge;
    enum class Row : uint8 {
        Body,
        Top,
        Title,
        Bottom
    };
    Row row = Row::Body;
    if (local.y > size.y - edge) {
        row = Row::Bottom;
    } else if (titleHeight <= edge * GraphCommentLowTitle) {
        // 낮은 띠는 위쪽 일부만 가장자리로 써서 제목을 잡을 자리를 남긴다.
        const float zone = math::Max(titleHeight, edge);
        if (local.y < zone * GraphCommentLowTitleEdge) {
            row = Row::Top;
        } else if (local.y < zone) {
            row = Row::Title;
        }
    } else if (local.y <= edge) {
        row = Row::Top;
    } else if (local.y <= titleHeight) {
        row = Row::Title;
    }

    const bool right = local.x > size.x - edge;
    const bool left = !right && local.x <= edge;
    switch (row) {
    case Row::Bottom:
        return right  ? GraphCommentZone::BottomRight
               : left ? GraphCommentZone::BottomLeft
                      : GraphCommentZone::Bottom;
    case Row::Top:
        return right  ? GraphCommentZone::TopRight
               : left ? GraphCommentZone::TopLeft
                      : GraphCommentZone::Top;
    case Row::Title:
    case Row::Body:
        break;
    }

    if (right) {
        return GraphCommentZone::Right;
    }

    if (left) {
        return GraphCommentZone::Left;
    }

    return row == Row::Title ? GraphCommentZone::Title : GraphCommentZone::None;
}

bool GraphCommentHolds(const Box2<float>& comment, const Box2<float>& item) noexcept {
    return item.min.x >= comment.min.x && item.min.y >= comment.min.y &&
           item.max.x <= comment.max.x && item.max.y <= comment.max.y;
}

Result<void> CollectGraphCommentContents(Span<const GraphBoxItem> nodes,
                                         Span<const GraphBoxItem> comments,
                                         const OrderedSet<Guid>& roots, OrderedSet<Guid>& outNodes,
                                         OrderedSet<Guid>& outComments) noexcept {
    // 볼 주석의 번호다. 새로 든 주석을 뒤에 더해 차례로 본다(주석마다 한 번).
    Array<usize> pending(outNodes.GetAllocator());
    for (usize index = 0; index < comments.Size(); ++index) {
        if (!roots.Contains(comments[index].id)) {
            continue;
        }

        if (auto added = AddOnce(outComments, comments[index].id); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto pushed = pending.TryPushBack(usize(index)); !pushed) {
            return pushed;
        }
    }

    for (usize at = 0; at < pending.Size(); ++at) {
        const GraphBoxItem& holder = comments[pending[at]];
        if (!holder.moveContents) {
            continue;
        }

        for (const GraphBoxItem& node : nodes) {
            if (!GraphCommentHolds(holder.box, node.box)) {
                continue;
            }

            if (auto added = AddOnce(outNodes, node.id); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        for (usize index = 0; index < comments.Size(); ++index) {
            if (index == pending[at] || !GraphCommentHolds(holder.box, comments[index].box)) {
                continue;
            }

            auto added = AddOnce(outComments, comments[index].id);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (!added.Value()) {
                continue;
            }

            if (auto pushed = pending.TryPushBack(usize(index)); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SortGraphCommentsForPaint(Span<const GraphBoxItem> comments,
                                       Array<usize>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(comments.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < comments.Size(); ++index) {
        (void)out.TryPushBack(usize(index)); // 예약했으므로 실패하지 않는다.
    }

    algo::Sort(out.View(), [comments](usize left, usize right) noexcept {
        const float leftArea = CommentArea(comments[left].box);
        const float rightArea = CommentArea(comments[right].box);
        return leftArea != rightArea ? leftArea > rightArea : left < right;
    });
    return Result<void>::Success();
}

Box2<float> MakeGraphCommentBox(Span<const Box2<float>> boxes, Vec2 point) noexcept {
    if (boxes.IsEmpty()) {
        const Vec2 at = SnapToGraphGrid(point);
        return Box2<float>(at, at + GraphCommentDefaultSize);
    }

    Vec2 low = boxes[0].min;
    Vec2 high = boxes[0].max;
    for (const Box2<float>& box : boxes) {
        low = {math::Min(low.x, box.min.x), math::Min(low.y, box.min.y)};
        high = {math::Max(high.x, box.max.x), math::Max(high.y, box.max.y)};
    }

    return Box2<float>(
        {FloorToGrid(low.x - GraphCommentPadding), FloorToGrid(low.y - GraphCommentPadding)},
        {CeilToGrid(high.x + GraphCommentPadding), CeilToGrid(high.y + GraphCommentPadding)});
}

bool IsGraphCommentEdge(GraphCommentZone zone) noexcept {
    return zone != GraphCommentZone::None && zone != GraphCommentZone::Title;
}

Box2<float> ResizeGraphCommentBox(const Box2<float>& start, GraphCommentZone zone,
                                  Vec2 delta) noexcept {
    const bool left = zone == GraphCommentZone::Left || zone == GraphCommentZone::TopLeft ||
                      zone == GraphCommentZone::BottomLeft;
    const bool right = zone == GraphCommentZone::Right || zone == GraphCommentZone::TopRight ||
                       zone == GraphCommentZone::BottomRight;
    const bool top = zone == GraphCommentZone::Top || zone == GraphCommentZone::TopLeft ||
                     zone == GraphCommentZone::TopRight;
    const bool bottom = zone == GraphCommentZone::Bottom || zone == GraphCommentZone::BottomLeft ||
                        zone == GraphCommentZone::BottomRight;
    const Vec2 size = start.Size();
    Box2<float> box = start;
    if (left) {
        box.min.x = start.max.x - ResizedLength(size.x, -delta.x);
    } else if (right) {
        box.max.x = start.min.x + ResizedLength(size.x, delta.x);
    }

    if (top) {
        box.min.y = start.max.y - ResizedLength(size.y, -delta.y);
    } else if (bottom) {
        box.max.y = start.min.y + ResizedLength(size.y, delta.y);
    }

    return box;
}

input::MouseCursor GraphCommentCursor(GraphCommentZone zone) noexcept {
    switch (zone) {
    case GraphCommentZone::Title:
        return input::MouseCursor::Move;
    case GraphCommentZone::Left:
    case GraphCommentZone::Right:
        return input::MouseCursor::ResizeHorizontal;
    case GraphCommentZone::Top:
    case GraphCommentZone::Bottom:
        return input::MouseCursor::ResizeVertical;
    case GraphCommentZone::TopLeft:
    case GraphCommentZone::BottomRight:
        return input::MouseCursor::ResizeNorthWestSouthEast;
    case GraphCommentZone::TopRight:
    case GraphCommentZone::BottomLeft:
        return input::MouseCursor::ResizeNorthEastSouthWest;
    case GraphCommentZone::None:
        break;
    }

    return input::MouseCursor::Arrow;
}

LinearColor GraphCommentTextColor(const LinearColor& background) noexcept {
    return background.Luminance() > CommentTextLuminance ? CommentDarkText : CommentLightText;
}

} // namespace rocks::editor
