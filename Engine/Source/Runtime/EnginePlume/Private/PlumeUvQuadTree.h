#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// UV 좌표의 삼각형 quadtree다(UE FNiagaraUvQuadTree — Docs/Design/Plume/09-DataPorts/
// 09.20.9-Pu8g3UvMapping.ko.md "quadtree"). StaticMesh 포트와 SkeletalMesh 포트(PU8g4)의 UV
// 매핑이 같이 쓴다. 뿌리 영역은 [0, 1]²이고 뿌리는 첫 넣기가 만든다. 원소는 (삼각형 번호, UV
// box)이고 원소 번호는 넣은 차례다(트리 안 저장 차례로만 쓴다 — 방문 함수에는 삼각형 번호를 넘긴다,
// PUD349).
//
// 사용 예:
//   PlumeUvQuadTree tree(allocator);
//   if (auto added = tree.Insert(triangle, uvBox); !added) { /* OutOfMemory */ }
//   tree.VisitElements(Box2<double>(uv, uv), [&](int32 found) noexcept { return keepGoing; });
//
// 스레드: 만들기는 한 스레드, 다 만든 뒤에는 여러 스레드가 함께 읽는다(바뀌지 않음).
class ROCKS_ENGINEPLUME_API PlumeUvQuadTree final {
public:
    // UE 매핑 만들기 인자(NiagaraMeshUvMapping.cpp 16)와 중복 넣기 임계(전역 0.25)다.
    static constexpr int32 DefaultNodeCapacity = 8;
    static constexpr int32 DefaultMaxDepth = 8;
    static constexpr double DuplicateThreshold = 0.25;
    // 자식 자리다(UE FSubTree::QuadNames 차례).
    static constexpr int32 TopLeft = 0;
    static constexpr int32 TopRight = 1;
    static constexpr int32 BottomLeft = 2;
    static constexpr int32 BottomRight = 3;
    static constexpr int32 NoChild = -1;

    // nodeCapacity는 나누기 전 잎의 내용 수, maxDepth는 나눌 수 있는 깊이 상한(뿌리 0)이다.
    explicit PlumeUvQuadTree(Allocator& allocator, int32 nodeCapacity = DefaultNodeCapacity,
                             int32 maxDepth = DefaultMaxDepth) noexcept;

    PlumeUvQuadTree(PlumeUvQuadTree&&) noexcept = default;
    PlumeUvQuadTree& operator=(PlumeUvQuadTree&&) noexcept = default;
    PlumeUvQuadTree(const PlumeUvQuadTree&) = delete;
    PlumeUvQuadTree& operator=(const PlumeUvQuadTree&) = delete;

    // 삼각형 triangle(box — 세 UV의 AABB)을 넣는다(UE Insert). 오류: box가 유효하지 않으면(비유한·
    // 뒤집힘) InvalidArgument(트리 그대로), 할당 실패 OutOfMemory(트리는 일부만 바뀌었을 수 있어
    // 버린다).
    Result<void> Insert(int32 triangle, const Box2<double>& box) noexcept;

    // box에 닿는(경계 포함) 원소의 삼각형 번호로 visit(int32) → bool을 부른다(UE VisitElements):
    // 노드 내용을 넣은 차례로 먼저 보고 닿는 자식을 BottomLeft·BottomRight·TopLeft·TopRight
    // 차례로 내려간다. visit가 거짓이면 바로 끝낸다. 중복 넣기 때문에 같은 원소를 여러 번 볼 수
    // 있다.
    template <class Visit>
    void VisitElements(const Box2<double>& box, Visit&& visit) const noexcept {
        if (!nodes_.IsEmpty()) {
            (void)VisitNode(0, box, visit);
        }
    }

    // 모든 원소와 노드를 지운다(UE Empty — 뿌리는 다음 넣기가 다시 만든다).
    void Clear() noexcept;

    // 시험·진단용 읽기다(노드 0이 뿌리).
    usize NodeCount() const noexcept {
        return nodes_.Size();
    }

    usize ElementCount() const noexcept {
        return elements_.Size();
    }

    const Box2<double>& NodeCoverage(usize node) const noexcept {
        return nodes_[node].coverage;
    }

    // 노드의 자식 번호다(잎이면 NoChild).
    int32 NodeChild(usize node, int32 quad) const noexcept {
        return nodes_[node].children[quad];
    }

    // 노드 내용(원소 번호 — 넣은 차례)이다.
    Span<const int32> NodeContents(usize node) const noexcept {
        return nodes_[node].contents.View();
    }

    int32 ElementTriangle(usize element) const noexcept {
        return elements_[element].triangle;
    }

    const Box2<double>& ElementBox(usize element) const noexcept {
        return elements_[element].box;
    }

private:
    struct Element {
        Box2<double> box;
        int32 triangle = 0;
    };

    struct Node {
        Node(Allocator& allocator, const Box2<double>& area) noexcept
            : coverage(area), contents(allocator) {
        }

        Box2<double> coverage;
        int32 children[4] = {NoChild, NoChild, NoChild, NoChild};
        Array<int32> contents;
    };

    // box가 닿는 자식 번호를 quads에 차례로 쓰고 수를 돌려준다(UE GetQuads — 잎이면 0).
    int32 Quads(const Node& node, const Box2<double>& box, int32 (&quads)[4]) const noexcept;

    Result<void> InsertElement(int32 node, int32 element, int32 depth) noexcept;
    Result<void> Split(int32 node) noexcept;

    template <class Visit>
    bool VisitNode(int32 index, const Box2<double>& box, Visit& visit) const noexcept {
        const Node& node = nodes_[static_cast<usize>(index)];
        for (const int32 content : node.contents) {
            const Element& element = elements_[static_cast<usize>(content)];
            if (box.Overlaps(element.box) && !visit(element.triangle)) {
                return false;
            }
        }

        int32 quads[4];
        const int32 count = Quads(node, box, quads);
        for (int32 quad = 0; quad < count; ++quad) {
            if (!VisitNode(quads[quad], box, visit)) {
                return false;
            }
        }

        return true;
    }

    Allocator* allocator_;
    int32 nodeCapacity_;
    int32 maxDepth_;
    Array<Node> nodes_;
    Array<Element> elements_;
};

} // namespace rocks
