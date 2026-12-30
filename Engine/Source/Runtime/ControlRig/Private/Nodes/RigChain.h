#pragma once

#include <Base/Types.h>
#include <ControlRig/RigElementRef.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

// 여러 요소를 이어진 것으로 다루는 노드가 함께 쓴다(Docs/Design/ControlRig 13.3절).
namespace rocks::rig_nodes {

// 사슬이나 나무로 이어진 요소와 그 global이다. 배열의 길이는 모두 같다. 메모리는 노드의 임시
// 배열이다.
struct RigChain {
    // 뿌리에서 끝의 차례다. 부모가 늘 앞이다.
    Span<uint32> elements;
    // 풀기 전이다.
    Span<Transform3d> before;
    // 푼 뒤다. Load가 before와 같게 채우고 노드가 고친다.
    Span<Transform3d> after;
    // 가중으로 섞은 것이다. Write가 쓴다.
    Span<Transform3d> blended;
    // 갈라지면 앞의 어느 요소에 이어져 있는지다(0번은 쓰지 않는다). 비어 있으면 바로 앞이다.
    Span<const uint32> parents;

    uint32 ParentOf(usize index) const noexcept {
        return parents.IsEmpty() ? static_cast<uint32>(index - 1) : parents[index];
    }

    // elements의 지금 global로 before와 after를 채운다.
    void Load(const RigHierarchy& hierarchy) noexcept;

    // before에서 after로 weight만큼 간 것을 쓴다. 자리는 섞지 않고 회전과 마디를 섞어 뿌리부터 다시
    // 잇는다. 그래야 가중이 1보다 작을 때도 마디가 짧아지지 않는다.
    void Write(RigExecutionContext& context, double weight, RigChildMotion children) noexcept;
};

// 요소가 least개보다 적으면 InvalidValue를 알리고 거짓이다.
bool HasEnoughItems(RigNodeContext& context, Span<const RigElementRef> items, usize least) noexcept;

// items를 사슬로 찾아 out에 적는다. 하나라도 틀리면 거짓이고 오류를 모두 알렸다: 없거나 자리가 없는
// 요소, 두 번 나온 요소, 앞의 것의 조상인 요소. out의 길이는 items와 같다.
bool FindChain(RigNodeContext& context, Span<const RigElementRef> items, Span<uint32> out) noexcept;

// 누구의 기억인지를 정하는 값이다(RigNodeContext::History의 owner). 요소나 차례가 다르면 다르다.
// elements는 FindChain이 찾은 것이다.
uint64 OwnerOf(const RigHierarchy& hierarchy, Span<const uint32> elements) noexcept;

// Initial에서 잰 from과 to 사이의 거리를 지금 from의 크기에 맞춘 것이다.
double RestLength(const RigHierarchy& hierarchy, uint32 from, uint32 to) noexcept;

} // namespace rocks::rig_nodes
