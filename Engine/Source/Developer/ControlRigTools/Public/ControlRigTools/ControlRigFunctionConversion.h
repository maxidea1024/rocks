#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>

// 접은 그래프와 함수를 서로 바꾸는 명령이다(Docs/Design/ControlRig 16.8절). 함수마다 명령을 out의
// 끝에 더하고, 부르는 쪽이 GraphMutator::Execute 한 번으로 실행한다(되돌리기도 한 번이다).
//
// 뜻을 지킬 수 없으면 명령을 더하지 않고 결과의 problem에 까닭을 준다. 그것은 오류가 아니다. 오류를
// 돌려주면 out을 버린다.
//
// 사용 예(접은 노드의 메뉴):
//   GraphCommandList commands(allocator);
//   auto made = BuildCollapsedToFunctionCommands(view, &layout, catalog, graph, node, "", ids,
//                                                commands);
//   if (!made) { return made.Error(); }
//   if (made.Value().problem != ControlRigConversionProblem::None) {
//       Show(ControlRigConversionMessage(made.Value().problem), made.Value().at);
//   } else {
//       mutator.Execute(source, mutator.Revision(), commands);
//   }
namespace rocks {

class ControlRigCatalog;
class ControlRigFunctionSource;

// 바꾸지 않은 까닭이다.
enum class ControlRigConversionProblem : uint8 {
    None,
    // 접은 그래프에서 이어진 실행 입력이나 출력이 둘 이상이다.
    ManyExecutionInputs,
    ManyExecutionOutputs,
    // 실행이 갈래나 반복의 안에서 바깥으로 나간다. 함수를 부르면 뒤의 노드가 언제나 돈다.
    ExecutionLeavesEarly,
    // 실행 줄이 접힌 그래프 안에서 끝난다. 그 뒤에 이을 자리가 없다.
    ExecutionEndsInside,
    // 바깥 반복의 Break나 Continue가 안에 있다.
    LoopIsOutside,
    // 이벤트 노드가 안에 있다.
    HasEvent,
    // 이어진 값의 타입을 정할 수 없다.
    TypeUnknown,
    // 지역 변수를 쓰는 노드가 있다.
    UsesLocalVariable,
    // 다른 rig의 변수가 이쪽 변수에 이어지지 않았다.
    VariableNotLinked,
    // 다른 rig의 함수가 이 rig의 함수를 다른 변수로 부른다. 이 rig 안에서는 그렇게 부를 수 없다.
    VariableLinkedOtherwise,
    // 없어진 핀에 연결이나 값이 남아 있다.
    HasOrphanedPin,
    // 함수가 없거나 읽을 수 없다.
    FunctionMissing,
    // 함수가 자기를 부른다.
    FunctionCallsItself,
    // 출력이 갈래나 반복의 안에서 정해진다.
    OutputIsConditional,
    // 부르는 노드가 아직 돌지 않았을 수 있는 곳에서 출력을 읽는다. 접은 그래프의 값은 읽을 때
    // 계산하지만 함수의 출력은 부른 뒤에만 있다.
    OutputReadBeforeCall,
    // 출력이 바깥의 노드를 거쳐 입력으로 돌아온다. 함수는 입력이 모두 있어야 부를 수 있다.
    OutputFeedsInput,
    // 입력의 값을 주는 노드가 부르기 앞에 돌지 않는다.
    InputNotReady,
    // Get Variable과 그 변수를 제자리에서 고치는 노드 사이에 경계가 있다. 함수의 입력과 출력은
    // 사본이라 변수가 바뀌지 않는다. 두 노드를 같은 쪽에 두면 바꿀 수 있다.
    VariableChangedAcross
};

// 화면에 보이는 영어 설명이다. None이면 비어 있다.
ROCKS_CONTROLRIGTOOLS_API StringView
ControlRigConversionMessage(ControlRigConversionProblem problem) noexcept;

struct ControlRigConversionResult {
    // 문제가 있는 자리다. 다른 rig의 함수 안이면 asset이 그 rig이고, 이 문서면 비어 있다.
    struct Place {
        Guid asset;
        Guid graph;
        Guid node;
        Name pin;
    };

    ControlRigConversionProblem problem = ControlRigConversionProblem::None;
    Place at;
    // 새 함수나 접힌 그래프와, 그것을 가리키는 새 노드다. 문제가 있으면 비어 있다.
    Guid graph;
    Guid node;
};

// graph의 접은 노드 collapsed를 함수와 그것을 부르는 노드로 바꾼다. 안의 노드는 id 그대로 함수로
// 옮긴다. name이 비어 있으면 접힌 그래프의 제목을 쓴다.
//
// - 이어진 실행 입력이 없으면 Pure 함수다.
// - 쓰지 않는 경계는 핀이 되지 않는다. 적지도 잇지도 않은 입력은 받는 핀의 값이 함수 핀의
//   기본값이 된다. 그 값이 하나가 아니면 핀을 만들지 않고, 안의 핀이 저마다 자기 값을 쓴다.
// - 접은 그래프의 입력은 쓰일 때 계산하고 함수의 입력은 부를 때 계산한다. 본을 옮긴 뒤에 읽던 값이
//   옮기기 전의 값이 될 수 있다.
//
// 인자: layout은 없으면 노드를 원점에 둔다. 오류: 없는 그래프나 접은 노드가 아님 NotFound, 발급과
// 할당의 오류.
ROCKS_CONTROLRIGTOOLS_API Result<ControlRigConversionResult> BuildCollapsedToFunctionCommands(
    const nodegraph::GraphReadView& view, const nodegraph::GraphDocumentLayout* layout,
    const ControlRigCatalog& catalog, Guid graph, Guid collapsed, StringView name,
    nodegraph::GraphIdSource& ids, nodegraph::GraphCommandList& out) noexcept;

// graph의 노드 call이 부르는 함수를 접은 그래프로 펴서 그 자리에 둔다. 함수는 그대로 둔다. 안의
// 노드는 복사하고 id는 새로 만든다.
//
// - 부르는 노드와 함수의 두 노드에서 핀의 성분에 이은 것은 Constant 노드를 거친다.
// - 다른 rig의 함수면 변수의 이름을 부르는 노드의 이음대로 바꾼다.
// - 함수의 입력은 부를 때 계산하고 접은 그래프의 입력은 쓰일 때 계산한다. 출력도 읽을 때의 값이
//   된다.
//
// 인자: self는 문서가 든 rig다. functions는 다른 rig의 문서와 배치를 찾는다. 없으면 이 문서의
// 함수만 본다. 오류: 없는 그래프나 부르는 노드가 아님 NotFound, 발급과 할당의 오류.
ROCKS_CONTROLRIGTOOLS_API Result<ControlRigConversionResult> BuildFunctionToCollapsedCommands(
    const nodegraph::GraphReadView& view, const nodegraph::GraphDocumentLayout* layout,
    const ControlRigCatalog& catalog, Guid self, const ControlRigFunctionSource* functions,
    Guid graph, Guid call, nodegraph::GraphIdSource& ids,
    nodegraph::GraphCommandList& out) noexcept;

// graph의 노드 call이 부르는 다른 rig의 함수를 이 문서에 복사하고 그 사본을 부르게 한다. 그 rig의
// 문서는 고치지 않는다. 결과의 graph는 사본이고 node는 call이다.
//
// - 그 함수가 부르는 같은 rig의 함수들도 함께 복사한다. 셋째 rig의 함수는 그대로 부른다.
// - 변수의 이름은 부르는 노드의 이음대로 바꾼다. 이 문서에서 복사한 함수를 같은 이음으로 부르는
// 다른
//   노드도 사본을 부른다. 이음이 다르면 두므로 따로 복사해야 한다.
// - 이 문서의 함수와 겹치는 이름에는 번호를 붙인다. 부르는 노드의 핀은 함수의 지금 핀에 맞춘다.
//
// 인자는 BuildFunctionToCollapsedCommands와 같다. 오류: 없는 그래프, 부르는 노드가 아님, 이미 이
// 문서의 함수 NotFound, 발급과 할당의 오류.
ROCKS_CONTROLRIGTOOLS_API Result<ControlRigConversionResult> BuildLocalizeFunctionCommands(
    const nodegraph::GraphReadView& view, const ControlRigCatalog& catalog, Guid self,
    const ControlRigFunctionSource* functions, Guid graph, Guid call, nodegraph::GraphIdSource& ids,
    nodegraph::GraphCommandList& out) noexcept;

} // namespace rocks
