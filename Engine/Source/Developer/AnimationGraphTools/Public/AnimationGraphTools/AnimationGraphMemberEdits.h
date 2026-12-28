#pragma once

#include <AnimationGraph/AnimationGraphParameter.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeNameCheck.h>

// 멤버의 편집이다(Docs/Design/AnimationGraph 24.7절). 파라미터는 문서 밖의 배열이고, 입력 pose는
// 문서의 노드다. 부르는 노드에서는 둘 다 핀이 되므로 이름을 함께 쓴다. 이름의 규칙은 컴파일러와
// 같다.
//
// 함수는 문서와 배열을 고치지 않는다. 문서를 고치는 명령만 만든다. 배열은 부르는 쪽이 같은 실행
// 취소 단계에서 고친다.
//
// 사용 예(파라미터의 이름):
//   const AnimationGraphMemberContext context{graph.document, nodes.Catalog(),
//                                             graph.parameters.View(), names, allocator};
//   nodegraph::GraphCommandList commands(allocator);
//   auto check = BuildAnimationParameterRename(context, index, typed, commands);
//   if (check && check.Value().IsValid()) {
//       // parameters[index].name을 typed.TrimAscii()로 바꾸고 commands를 실행한다.
//   }
//
// 스레드: 문서의 소유 스레드.
namespace rocks {

class AnimationGraphCatalog;

// 새 파라미터의 이름이다. 겹치면 뒤에 번호가 붙는다.
inline constexpr StringView NewAnimationParameterName = "NewParameter";

// 함수가 함께 쓰는 재료다. 가리키는 것은 호출 동안 산다.
struct AnimationGraphMemberContext {
    const nodegraph::GraphDocument& document;
    const AnimationGraphCatalog& catalog;
    Span<const AnimationGraphParameter> parameters;
    NamePool& names;
    Allocator& allocator;
};

// 문서에 놓을 노드의 종류와 속성이다.
struct AnimationGraphNewNode {
    explicit AnimationGraphNewNode(Allocator& allocator) noexcept : properties(allocator) {
    }

    Name type;
    Array<uint8> properties;
};

// index번째 파라미터의 이름으로 text를 쓸 수 있는지다. 새 파라미터면 IndexNone을 준다. 앞뒤 빈칸은
// 자르고 본다. 지금 이름과 글자까지 같으면 바른 이름이다.
//
// 오류: index가 범위를 벗어남 InvalidArgument, 이름과 할당의 오류.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<nodegraph::NodeNameCheck>
CheckAnimationParameterName(const AnimationGraphMemberContext& context, usize index,
                            StringView text) noexcept;

// 위와 같이 검사하고, 옛 이름을 읽는 노드의 이름을 바꾸는 명령을 out 끝에 더한다. 옛 이름이 다른
// 파라미터와 겹치면 명령이 없다. 노드가 어느 것을 읽는지 알 수 없다. 이름에 문제가 있거나 지금
// 이름과 같으면 out은 그대로다.
//
// 오류: 위와 같고, 노드의 속성을 다시 쓰지 못함. 실패하면 out에 쓰다 만 명령이 남을 수 있다.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<nodegraph::NodeNameCheck>
BuildAnimationParameterRename(const AnimationGraphMemberContext& context, usize index,
                              StringView text, nodegraph::GraphCommandList& out) noexcept;

// graph에 있는 입력 pose node의 이름을 text로 바꾸는 명령을 out 끝에 더한다. 빈칸과 같은 이름은
// 위와 같다.
//
// 오류: 그래프나 노드가 없음 NotFound, 입력 pose가 아님 Unsupported, 이름과 속성, 할당의 오류.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<nodegraph::NodeNameCheck>
BuildAnimationInputPoseRename(const AnimationGraphMemberContext& context, Guid graph, Guid node,
                              StringView text, nodegraph::GraphCommandList& out) noexcept;

// 파라미터와 입력 pose가 쓰지 않는 이름을 out에 쓴다. base가 비어 있으면 base다. 아니면
// "base_1"부터 찾는다. out은 먼저 비운다.
//
// 오류: base나 만든 이름이 규칙에 맞지 않음 InvalidArgument, 이름과 할당의 오류.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
MakeAnimationMemberName(const AnimationGraphMemberContext& context, StringView base,
                        StringBuilder<>& out) noexcept;

// parameter를 읽는 노드를 out에 만든다.
//
// 오류: 그 타입의 노드가 없음 NotFound, 이름과 할당의 오류.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
MakeAnimationParameterNode(const AnimationGraphMemberContext& context,
                           const AnimationGraphParameter& parameter,
                           AnimationGraphNewNode& out) noexcept;

// 겹치지 않는 이름의 새 입력 pose를 out에 만든다. 메뉴로 만드는 노드와 달리 파라미터의 이름도
// 피한다. 오류는 MakeAnimationMemberName, MakeAnimationParameterNode와 같다.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
MakeAnimationInputPoseNode(const AnimationGraphMemberContext& context,
                           AnimationGraphNewNode& out) noexcept;

} // namespace rocks
