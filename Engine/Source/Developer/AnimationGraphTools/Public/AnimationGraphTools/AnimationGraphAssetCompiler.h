#pragma once

#include <AnimationGraphTools/AnimationGraphAssetCompileOptions.h>
#include <AnimationGraphTools/AnimationGraphCompiler.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class AnimationGraph;
class ObjectRegistry;

#if ROCKS_WITH_EDITOR_DATA

// 그래프 에셋을 컴파일한다(Docs/Design/AnimationGraph 13.10절). 참조 배열에서 에셋의 정보를 읽고
// CompileAnimationGraph를 부른다. 옛 버전의 노드가 있으면 문서의 사본을 옮겨 컴파일한다. 에셋은
// 바꾸지 않는다.
//
// 오류: 참조 배열에 빈 원소나 겹친 에셋이 있음 NotFound(SyncAnimationGraphReferences로 고친다),
// 나머지는 CompileAnimationGraph와 같다.
// 스레드: registry의 소유 스레드.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
CompileAnimationGraphAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const AnimationGraph& graph, const AnimationDocumentNodeRegistry& nodes,
                           Allocator& allocator, nodegraph::GraphDiagnosticList& diagnostics,
                           Array<uint8>& out,
                           const AnimationGraphAssetCompileOptions& options = {}) noexcept;

// 컴파일해서 graph의 프로그램에 넣는다. 편집기가 저장하거나 미리 볼 때, 배열을 맞춘 뒤에 부른다.
// 실패하면 프로그램을 비운다. 옛 프로그램이 새 문서인 것처럼 재생되지 않게 하기 위해서다.
//
// 사용 예:
//   nodegraph::GraphDiagnosticList diagnostics(allocator);
//   auto updated = UpdateAnimationGraphProgram(registry, access, graph, nodes, allocator,
//                                              diagnostics);
//
// 오류: graph를 찾지 못함, CompileAnimationGraphAsset의 오류.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
UpdateAnimationGraphProgram(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle graph, const AnimationDocumentNodeRegistry& nodes,
                            Allocator& allocator, nodegraph::GraphDiagnosticList& diagnostics,
                            const AnimationGraphAssetCompileOptions& options = {}) noexcept;

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
