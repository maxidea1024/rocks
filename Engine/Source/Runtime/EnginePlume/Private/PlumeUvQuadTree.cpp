#include "PlumeUvQuadTree.h"

#include <Core/Math/Vector2.h>
#include <Core/Move.h>

// UV quadtree 넣기·나누기다(UE NiagaraUvQuadTree.cpp — Docs/Design/Plume/09-DataPorts/
// 09.20.9-Pu8g3UvMapping.ko.md "quadtree").
namespace rocks {

namespace {

// 뿌리 영역 [0, 1]²다(UE AddDefaultSubTree).
constexpr Box2<double> RootCoverage{Vec2d(0.0, 0.0), Vec2d(1.0, 1.0)};

double Larger(double a, double b) noexcept {
    return a > b ? a : b;
}

double Smaller(double a, double b) noexcept {
    return a < b ? a : b;
}

// box와 coverage가 겹친 넓이다(UE Split — 겹침 min·max, 뒤집히면 넓이 0).
double OverlapArea(const Box2<double>& box, const Box2<double>& coverage) noexcept {
    const Vec2d low(Larger(box.min.x, coverage.min.x), Larger(box.min.y, coverage.min.y));
    const Vec2d high(Smaller(box.max.x, coverage.max.x), Smaller(box.max.y, coverage.max.y));
    return Box2<double>(low, Vec2d(Larger(low.x, high.x), Larger(low.y, high.y))).Area();
}

} // namespace

PlumeUvQuadTree::PlumeUvQuadTree(Allocator& allocator, int32 nodeCapacity, int32 maxDepth) noexcept
    : allocator_(&allocator), nodeCapacity_(nodeCapacity), maxDepth_(maxDepth), nodes_(allocator),
      elements_(allocator) {
}

void PlumeUvQuadTree::Clear() noexcept {
    nodes_.Clear();
    elements_.Clear();
}

Result<void> PlumeUvQuadTree::Insert(int32 triangle, const Box2<double>& box) noexcept {
    if (!box.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (nodes_.IsEmpty()) {
        if (auto root = nodes_.TryEmplaceBack(*allocator_, RootCoverage); !root) {
            return Result<void>::Failure(root.Error());
        }
    }

    Element element;
    element.box = box;
    element.triangle = triangle;
    if (auto pushed = elements_.TryPushBack(element); !pushed) {
        return pushed;
    }

    return InsertElement(0, static_cast<int32>(elements_.Size() - 1), 0);
}

int32 PlumeUvQuadTree::Quads(const Node& node, const Box2<double>& box,
                             int32 (&quads)[4]) const noexcept {
    if (node.children[0] == NoChild) {
        return 0;
    }

    const Vec2d center = node.coverage.Center();
    const bool negX = box.min.x <= center.x;
    const bool negY = box.min.y <= center.y;
    const bool posX = box.max.x >= center.x;
    const bool posY = box.max.y >= center.y;
    int32 count = 0;
    if (negX && negY) {
        quads[count++] = node.children[BottomLeft];
    }

    if (posX && negY) {
        quads[count++] = node.children[BottomRight];
    }

    if (negX && posY) {
        quads[count++] = node.children[TopLeft];
    }

    if (posX && posY) {
        quads[count++] = node.children[TopRight];
    }

    return count;
}

Result<void> PlumeUvQuadTree::InsertElement(int32 node, int32 element, int32 depth) noexcept {
    const Box2<double> box = elements_[static_cast<usize>(element)].box;
    int32 quads[4];
    const int32 count = Quads(nodes_[static_cast<usize>(node)], box, quads);
    if (count == 0) {
        // 잎이다. 깊이 상한이거나 칸이 남았으면 내용에 더하고, 아니면 나눈 뒤 다시 넣는다(UE도
        // 모든 원소가 잎보다 큰 경우의 끝없는 나누기를 깊이로 막는다).
        Node& leaf = nodes_[static_cast<usize>(node)];
        if (depth >= maxDepth_ || leaf.contents.Size() < static_cast<usize>(nodeCapacity_)) {
            return leaf.contents.TryPushBack(element);
        }

        if (auto split = Split(node); !split) {
            return split;
        }

        return InsertElement(node, element, depth);
    }

    if (count == 1) {
        return InsertElement(quads[0], element, depth + 1);
    }

    Node& parent = nodes_[static_cast<usize>(node)];
    if (box.Area() / parent.coverage.Area() > DuplicateThreshold) {
        return parent.contents.TryPushBack(element);
    }

    for (int32 quad = 0; quad < count; ++quad) {
        if (auto inserted = InsertElement(quads[quad], element, depth + 1); !inserted) {
            return inserted;
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeUvQuadTree::Split(int32 node) noexcept {
    const usize index = static_cast<usize>(node);
    const Box2<double> coverage = nodes_[index].coverage;
    const Vec2d center = coverage.Center();
    const Vec2d extent = coverage.Extent();
    // UE Split의 네 영역이다(TL = (min.x, c.y)–(c.x, max.y), TR = c–max, BL = min–c, BR = (c.x,
    // min.y)–(max.x, c.y)).
    const Box2<double> areas[4] = {
        Box2<double>(Vec2d(center.x - extent.x, center.y), Vec2d(center.x, center.y + extent.y)),
        Box2<double>(center, coverage.max),
        Box2<double>(coverage.min, center),
        Box2<double>(Vec2d(center.x, center.y - extent.y), Vec2d(center.x + extent.x, center.y)),
    };
    if (auto reserved = nodes_.TryReserve(nodes_.Size() + 4); !reserved) {
        return reserved;
    }

    for (int32 quad = 0; quad < 4; ++quad) {
        if (auto child = nodes_.TryEmplaceBack(*allocator_, areas[quad]); !child) {
            return Result<void>::Failure(child.Error());
        }

        nodes_[index].children[quad] = static_cast<int32>(nodes_.Size() - 1);
    }

    // 기존 내용을 다시 나눈다: 닿는 자식이 하나면 그 자식, 여럿이면 노드와 겹친 넓이 비율이
    // 임계보다 크면 노드에 남기고 아니면 닿는 자식 모두에 둔다.
    Array<int32> kept(*allocator_);
    const Array<int32> contents = Move(nodes_[index].contents);
    nodes_[index].contents = Array<int32>(*allocator_);
    for (const int32 content : contents) {
        const Box2<double>& box = elements_[static_cast<usize>(content)].box;
        int32 quads[4];
        const int32 count = Quads(nodes_[index], box, quads);
        if (count == 1) {
            if (auto pushed = nodes_[static_cast<usize>(quads[0])].contents.TryPushBack(content);
                !pushed) {
                return pushed;
            }

            continue;
        }

        if (OverlapArea(box, coverage) / coverage.Area() > DuplicateThreshold) {
            if (auto pushed = kept.TryPushBack(content); !pushed) {
                return pushed;
            }

            continue;
        }

        for (int32 quad = 0; quad < count; ++quad) {
            if (auto pushed = nodes_[static_cast<usize>(quads[quad])].contents.TryPushBack(content);
                !pushed) {
                return pushed;
            }
        }
    }

    nodes_[index].contents = Move(kept);
    return Result<void>::Success();
}

} // namespace rocks
