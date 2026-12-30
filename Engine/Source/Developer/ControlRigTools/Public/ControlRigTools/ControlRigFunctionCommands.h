#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>

// 함수를 만들고 고치는 명령이다(Docs/Design/ControlRig 16.8절). 함수마다 명령을 out의 끝에 더하고,
// 부르는 쪽이 GraphMutator::Execute 한 번으로 실행한다(되돌리기도 한 번이다). 실패하면 out을
// 버린다.
//
// 사용 예(함수를 만들고 연다):
//   GraphCommandList commands(allocator);
//   auto id = BuildCreateFunctionCommands(mutator.View(), catalog, "Reach", ids, commands);
//   if (id && mutator.Execute(source, mutator.Revision(), commands)) { OpenGraph(id.Value()); }
namespace rocks {

class ControlRigCatalog;
class ControlRigFunctionSource;

// 빈 함수를 만들고 그 id를 준다. name이 비어 있으면 "Function"이고, 문서의 다른 함수와 겹치면
// 번호를 붙인다. 오류: 발급과 할당의 오류.
ROCKS_CONTROLRIGTOOLS_API Result<Guid>
BuildCreateFunctionCommands(const nodegraph::GraphReadView& view, const ControlRigCatalog& catalog,
                            StringView name, nodegraph::GraphIdSource& ids,
                            nodegraph::GraphCommandList& out) noexcept;

// 함수의 두 노드에 넣을 새 속성이다. 바꾸지 않는 노드는 비운다.
struct ControlRigFunctionSignature {
    // ControlRigFunctionInputProperties의 Record다.
    Span<const uint8> input;
    // ControlRigFunctionOutputProperties의 Record다.
    Span<const uint8> output;
};

// 함수의 이름, 핀, Pure, 지역 변수를 바꾼다. 시작과 끝의 노드의 속성을 화면에서 고칠 때 쓴다.
// SetNodeProperties를 바로 쓰면 다른 노드가 옛 핀을 갖는다. 함께 하는 일은 이렇다.
// - 이 문서에서 함수를 부르는 모든 노드의 핀을 맞춘다. 타입이 바뀐 핀에 적은 값은 지운다.
// - 새로 더하거나 복사한 핀(빈 id나 겹치는 id)에 새 id를 준다.
// - 두 노드의 Pure를 같게 한다. input이 있으면 그것을, 아니면 output의 것을 쓴다.
// - 다른 함수와 겹치는 이름에 번호를 붙인다. 비우면 "Function"이다. 그래프의 제목도 바꾼다.
// - 출력이 생겼는데 끝의 노드가 없으면 만든다.
// - 지역 변수 하나의 이름만 바뀌었으면 그 변수를 쓰는 노드의 이름도 바꾼다.
//
// 인자: self는 문서가 든 rig다. 오류: 함수가 없거나 시작 노드가 하나가 아님 NotFound, 읽을 수 없는
// 속성, 발급과 할당의 오류.
ROCKS_CONTROLRIGTOOLS_API Result<void> BuildFunctionSignatureCommands(
    const nodegraph::GraphReadView& view, const ControlRigCatalog& catalog, Guid self,
    Guid function, const ControlRigFunctionSignature& signature, nodegraph::GraphIdSource& ids,
    nodegraph::GraphCommandList& out) noexcept;

// 부르는 노드를 함수의 지금 이름과 핀에 맞춘다. 다른 rig의 함수가 바뀌었을 때 쓴다. 맞추지 않아도
// 컴파일은 함수의 지금 핀으로 한다. only가 있으면 그 노드만, 없으면 문서 전체다. 이미 맞거나 함수를
// 찾을 수 없는 노드에는 명령이 없다.
//
// 인자: self는 문서가 든 rig다. functions는 다른 rig의 문서를 찾는다. 없으면 이 문서의 함수만 본다.
// 오류: 할당 실패.
ROCKS_CONTROLRIGTOOLS_API Result<void>
BuildRefreshFunctionCallCommands(const nodegraph::GraphReadView& view,
                                 const ControlRigCatalog& catalog, Guid self,
                                 const ControlRigFunctionSource* functions, Guid only,
                                 nodegraph::GraphCommandList& out) noexcept;

} // namespace rocks
