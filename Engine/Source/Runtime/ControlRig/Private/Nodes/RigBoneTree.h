#pragma once

#include <Base/Types.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Containers/Span.h>

namespace rocks::rig_nodes {

// 뿌리에서 몇 개의 본까지 가는 길에 있는 본만 모은 나무다(Docs/Design/ControlRig 13.8절). 배열은
// 부르는 쪽이 준다.
//
// 사용 예:
//   tree.Begin(root);
//   for (const uint32 end : ends) { tree.AddPath(hierarchy, end); }
//   tree.Order();
//   for (uint32 node = 0; node < tree.count; ++node) { tree.elements[node]; tree.parents[node]; }
struct RigBoneTree {
    // 노드에 없는 요소다.
    static constexpr uint32 NoNode = RigHierarchy::NoElement;

    // 노드마다 하나다. 길이는 모을 노드의 수보다 짧지 않다.
    Span<uint32> elements;
    // 부모 노드다. 0번은 0이다. 부모가 늘 앞이다.
    Span<uint32> parents;
    // Order가 쓰는 작업 자리다.
    Span<uint32> found;
    Span<uint32> foundParents;
    Span<uint32> firstChildren;
    Span<uint32> nextSiblings;
    // 요소마다 하나다.
    Span<uint32> nodeOf;
    // 요소마다 하나다. 참이면 노드가 되지 않고 부모를 따라간다. AddPath의 끝은 참이어도 노드다.
    Span<bool> isSkipped;
    uint32 count = 0;

    // root만 있는 나무로 시작한다.
    void Begin(uint32 root) noexcept;

    // element와 뿌리까지의 요소를 더한다. element는 뿌리이거나 그 아래여야 한다.
    void AddPath(const RigHierarchy& hierarchy, uint32 element) noexcept;

    // 노드를 깊이 우선으로 늘어놓는다. 형제는 요소의 번호 순이다. 부르기 전의 elements, parents,
    // nodeOf는 쓸 수 없다. 더한 차례와 상관없이 같은 결과가 나온다.
    void Order() noexcept;
};

} // namespace rocks::rig_nodes
