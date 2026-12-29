#pragma once

#include <Base/Compiler.h>
#include <ControlRigTools/ControlRigDebugNodes.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ControlRig;
class ControlRigDocumentNodeRegistry;
class ControlRigFunctionSource;
class ControlRigModuleRigs;
class ObjectRegistry;
struct ControlRigSourceMap;

#if ROCKS_WITH_EDITOR_DATA

// rig 에셋을 컴파일한다(Docs/Design/ControlRig 8.9절). 요소로 계층을 만들어 보고
// CompileControlRigGraph를 부른다. 옛 버전의 노드가 있으면 문서의 사본을 옮겨 컴파일한다. 에셋은
// 바꾸지 않는다.
//
// 계층의 잘못은 ControlRigDiagnosticCode::InvalidHierarchy로 하나씩 알리고 핀 칸에 요소의 이름을
// 적는다. 계층이 틀려도 그래프까지 보아 한 번에 모두 알린다. debugNodes가 Remove이면 디버그 노드를
// 뺀 프로그램이다. 배포용 쿠킹이 쓴다. functions는 다른 rig의 함수를 찾는 곳이다. 없으면 그런
// 노드가 FunctionMissing이다. modules는 조립 rig의 모듈들이 가리키는 에셋이다. 없으면 모듈마다
// 에셋을 찾지 못했다고 알린다.
//
// 조립 rig면 모듈 목록을 게임이 로드할 때와 같은 규칙으로 검사하고 InvalidModule로 알린다. 핀 칸에
// 모듈의 이름을 적는다. 프로그램에는 변수만 든다(18.5절).
//
// 오류: CompileControlRigGraph와 같다. 스레드: rig의 소유 스레드.
ROCKS_CONTROLRIGTOOLS_API Result<void>
CompileControlRigAsset(const ControlRig& rig, const ControlRigDocumentNodeRegistry& nodes,
                       Allocator& allocator, nodegraph::GraphDiagnosticList& diagnostics,
                       Array<uint8>& out, ControlRigSourceMap* sourceMap = nullptr,
                       ControlRigDebugNodes debugNodes = ControlRigDebugNodes::Keep,
                       const ControlRigFunctionSource* functions = nullptr,
                       const ControlRigModuleRigs* modules = nullptr) noexcept;

// 컴파일해서 rig의 프로그램에 넣는다. 편집기가 저장하거나 미리 볼 때 부른다. 실패하면 프로그램을
// 비운다. 옛 프로그램이 새 문서인 것처럼 돌지 않게 하기 위해서다. 디버그 노드는 남긴다. 조립 rig면
// 모듈 rig들을 registry에서 찾는다.
//
// 사용 예:
//   nodegraph::GraphDiagnosticList diagnostics(allocator);
//   auto updated = UpdateControlRigProgram(registry, access, rig, nodes, allocator, diagnostics);
//
// 오류: rig를 찾지 못함, CompileControlRigAsset의 오류.
ROCKS_CONTROLRIGTOOLS_API Result<void>
UpdateControlRigProgram(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle rig, const ControlRigDocumentNodeRegistry& nodes,
                        Allocator& allocator, nodegraph::GraphDiagnosticList& diagnostics,
                        ControlRigSourceMap* sourceMap = nullptr,
                        const ControlRigFunctionSource* functions = nullptr) noexcept;

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
