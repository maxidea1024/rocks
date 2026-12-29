#pragma once

#include <Base/Guid.h>
#include <ControlRig/ControlRigConnector.h>
#include <ControlRig/ControlRigVariable.h>
#include <ControlRigTools/ControlRigDebugNodes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::nodegraph {

class NodeTypeRegistry;

} // namespace rocks::nodegraph

namespace rocks {

class ControlRigCatalog;
class ControlRigFunctionSource;
class RigHierarchy;
struct ControlRigSourceMap;

// 컴파일 입력이다. 모두 컴파일하는 동안 살아 있어야 한다.
struct ControlRigCompileInput {
    const nodegraph::GraphDocument& document;
    // 에셋의 변수다. 쓰지 않는 것도 순서대로 프로그램에 들어간다.
    Span<const ControlRigVariable> variables;
    // 에셋의 계층이다. 핀이 가리키는 요소가 있는지 본다. 없으면 보지 않는다.
    const RigHierarchy* hierarchy = nullptr;
    // catalog를 등록하고 맞춘 등록표다.
    const nodegraph::NodeTypeRegistry& registry;
    const ControlRigCatalog& catalog;
    // 진단에 적는 rig 에셋의 id다.
    Guid asset;
    ControlRigDebugNodes debugNodes = ControlRigDebugNodes::Keep;
    // 다른 rig의 함수를 찾는 곳이다. 없으면 이 문서의 함수만 부를 수 있다.
    const ControlRigFunctionSource* functions = nullptr;
    // 에셋의 커넥터다. 핀이 가리키는 커넥터가 있는지 본다.
    Span<const ControlRigConnector> connectors = {};
    // 조립 rig인지다. 그러면 이벤트가 아무것도 하지 않아야 하고, 이벤트 없는 프로그램을 낸다.
    bool isModular = false;
    // 어느 이벤트도 부르지 않는 함수의 잘못을 경고로 낮추지 않고 원래 수준으로 적는다. 그래도
    // 컴파일은 성공한다. 함수를 만드는 임포터가 함수마다 성한지 볼 때 쓴다.
    bool reportsUnusedErrors = false;
};

// rig의 그래프를 프로그램의 바이트(RigProgramFile)로 컴파일한다(Docs/Design/ControlRig 8.7절).
// out은 먼저 비운다.
//
// 진단은 diagnostics 끝에 더한다. 코드는 ControlRigDiagnosticCode이고, 문서의 불변식을 어겼으면
// NodeGraph의 규칙 번호다. 접힌 그래프 안의 노드는 원래 그래프와 노드로 적는다. 변수의 진단은 핀
// 칸에 변수의 이름을 적는다. 경고만 있으면 컴파일은 성공한다.
//
// 이 문서의 함수 안의 진단은 그 함수의 노드에 한 번 적는다. 다른 rig의 함수 안의 오류는 이 문서에
// 있는 부르는 노드에 적는다. 그 안의 경고는 그 rig를 컴파일할 때 나오므로 여기서는 적지 않는다.
//
// 컴파일에 성공하면 어느 이벤트에서도 부르지 않는 함수를 하나씩 검사한다. 거기서 찾은 것은 모두
// 경고다(reportsUnusedErrors면 원래 수준이다). 고치는 중인 함수가 rig를 멈추지 않는다. 계층이 없는
// rig의 함수가 가리키는 요소와, 이 rig에 없는 이벤트의 이름은 알리지 않는다. 부르는 rig의 것일 수
// 있다.
//
// 같은 입력에서는 같은 바이트가 나온다. 노드의 id와 문서 안의 순서가 달라도 이어진 모양과 속성이
// 같으면 같다.
//
// 사용 예:
//   nodegraph::GraphDiagnosticList diagnostics(allocator);
//   Array<uint8> program(allocator);
//   auto compiled = CompileControlRigGraph(input, allocator, diagnostics, program);
//   if (!compiled && compiled.Error() == ErrorCode::InvalidArgument) {
//       // diagnostics.items에 까닭과 위치가 있다
//   }
//
// 오류: 문서가 잘못됨 InvalidArgument(오류 진단이 하나 이상 있다), catalog가 등록되지 않았거나 실행
// 등록표보다 낡음 NotReady, 이름과 할당의 오류. 실패하면 out과 sourceMap은 비어 있다.
// 스레드: 게임 스레드. 노드의 등록이 바뀌는 동안 부르지 않는다.
ROCKS_CONTROLRIGTOOLS_API Result<void>
CompileControlRigGraph(const ControlRigCompileInput& input, Allocator& allocator,
                       nodegraph::GraphDiagnosticList& diagnostics, Array<uint8>& out,
                       ControlRigSourceMap* sourceMap = nullptr) noexcept;

} // namespace rocks
