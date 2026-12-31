#pragma once

#include <AnimationGraph/AnimationNodeType.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeNameCheck.h>

// 문서에 적힌 노드의 이름을 다루는 규칙이다(Docs/Design/AnimationGraph 16.3절, 24.7절). 노드의
// 이름 칸, 새 노드의 이름, 멤버의 편집이 함께 쓴다. 규칙은 컴파일러와 같다.
namespace rocks {

class AnimationGraphCatalog;

// 이름이 있는 노드의 속성이다.
inline constexpr StringView AnimationNodeNameField = "name";

// 상태 기계를 읽는 값 노드의 속성이다. machine이 비었으면 둘러싼 상태 기계다.
inline constexpr StringView AnimationNodeMachineField = "machine";
inline constexpr StringView AnimationNodeStateField = "state";

// 별칭이 가리키는 상태의 id와 모두 가리키는지를 적는 속성이다.
inline constexpr StringView AnimationAliasStatesField = "states";
inline constexpr StringView AnimationAliasAllStatesField = "allStates";

// 전이가 자기 자신으로 갈 수 있는지, 껐는지, 섞는 방식을 적는 속성이다.
inline constexpr StringView AnimationTransitionAllowSelfField = "allowSelf";
inline constexpr StringView AnimationTransitionDisabledField = "disabled";
inline constexpr StringView AnimationTransitionModeField = "mode";

// 전이 노드의 핀이다.
inline constexpr StringView AnimationTransitionFromPin = "From";
inline constexpr StringView AnimationTransitionToPin = "To";

// 새 입력 pose의 이름이다. 겹치면 뒤에 번호가 붙는다.
inline constexpr StringView NewAnimationInputPoseName = "Input";

// 별칭이 가리킬 수 있는 종류다.
constexpr bool IsAnimationState(AnimationNodeKind kind) noexcept {
    return kind == AnimationNodeKind::State || kind == AnimationNodeKind::StateJunction;
}

// 상태 기계 그래프에서 이름을 함께 쓰는 종류다.
constexpr bool IsAnimationMachinePart(AnimationNodeKind kind) noexcept {
    return IsAnimationState(kind) || kind == AnimationNodeKind::StateAlias;
}

// 두 종류의 이름이 겹치면 안 되는지다.
constexpr bool SharesAnimationName(AnimationNodeKind left, AnimationNodeKind right) noexcept {
    return left == right || (IsAnimationMachinePart(left) && IsAnimationMachinePart(right));
}

// 글자만 보고 정하는 이름의 규칙이다. isInPath면 부르는 경로(19.2절)에 드는 이름이다. 빈 글은
// Reserved다. 비었는지는 부르는 쪽이 먼저 본다.
nodegraph::NodeNameCheck CheckAnimationNameText(StringView name, bool isInPath) noexcept;

// node의 글 속성 field가 text와 같은 이름인지다. 읽을 수 없으면 거짓이다. 컴파일이 진단한다.
//
// 오류: 할당 실패.
Result<bool> IsAnimationNodeText(const nodegraph::GraphNode& node, const AnimationNodeType& type,
                                 StringView field, StringView text, Allocator& allocator) noexcept;

// graph에 있는 node의 글 속성 field를 text로 바꾸는 명령을 out에 더한다. 나머지 속성은 그대로다.
//
// 오류: 속성을 읽을 수 없음, 할당 실패.
Result<void> SetAnimationNodeText(Guid graph, const nodegraph::GraphNode& node,
                                  const AnimationNodeType& type, StringView field, StringView text,
                                  Allocator& allocator, nodegraph::GraphCommandList& out) noexcept;

// node의 속성에서 글 속성 field만 text로 바꾼 것을 out에 쓴다. out은 node의 바이트가 아니어야 한다.
//
// 오류: 속성을 읽을 수 없음, 할당 실패.
Result<void> WriteAnimationNodeText(const nodegraph::GraphNode& node, const AnimationNodeType& type,
                                    StringView field, StringView text, Allocator& allocator,
                                    Array<uint8>& out) noexcept;

// type인 node와 이름이 겹치면 안 되는 다른 노드 가운데 name인 것이 문서에 있는지다. graph는 node가
// 있는 그래프다. isSameKindOnly면 종류가 같은 것만 본다. 읽을 수 없는 노드는 건너뛴다.
//
// 오류: 할당 실패.
Result<bool> HasOtherAnimationNodeName(const nodegraph::GraphDocument& document,
                                       const AnimationGraphCatalog& catalog,
                                       const nodegraph::Graph& graph,
                                       const nodegraph::GraphNode& node,
                                       const AnimationNodeType& type, StringView name,
                                       bool isSameKindOnly, Allocator& allocator) noexcept;

// 상태 기계의 그래프 machine을 가진 노드의 이름을 out에 쓴다. 값 노드가 이름으로 찾을 수 없으면
// 비운다: 상태 기계의 그래프가 아니거나, 이름이 없거나, 읽을 수 없거나, 다른 상태 기계와 겹친다.
//
// 오류: 할당 실패.
Result<void> ReadAnimationMachineName(const nodegraph::GraphDocument& document,
                                      const AnimationGraphCatalog& catalog,
                                      const nodegraph::Graph& machine, Allocator& allocator,
                                      String& out) noexcept;

// graph에서 kind와 겹치면 안 되는 이름을 out 끝에 더한다. 이름이 비었거나 읽을 수 없는 노드는
// 건너뛴다.
//
// 오류: 할당 실패.
Result<void> CollectAnimationNodeNamesIn(const nodegraph::Graph& graph, AnimationNodeKind kind,
                                         const AnimationGraphCatalog& catalog, Allocator& allocator,
                                         Array<String>& out) noexcept;

// 문서에서 kind와 겹치면 안 되는 이름을 out 끝에 더한다. 이름이 비었거나 읽을 수 없는 노드는
// 건너뛴다.
//
// 오류: 할당 실패.
Result<void> CollectAnimationNodeNames(const nodegraph::GraphDocument& document,
                                       AnimationNodeKind kind, const AnimationGraphCatalog& catalog,
                                       Allocator& allocator, Array<String>& out) noexcept;

} // namespace rocks
