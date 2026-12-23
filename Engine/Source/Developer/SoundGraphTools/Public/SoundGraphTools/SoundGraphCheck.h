#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <Object/ObjectHandle.h>
#include <SoundGraphTools/SoundGraphReferences.h>

// SoundGraph·Patch 문서 검사다(Docs/Design/AudioSystem 3.60a.5절). 편집기가 편집할 때마다 불러 노드
// 마커와 재생 가능 여부를 정한다. 쿠킹·재생과 같은 컴파일러를 쓰지만 에셋의 참조 배열 대신 문서에서
// 모은 id를 쓴다. 그래서 에셋을 바꾸지 않고, 문서가 부르는 Patch의 패키지만 연다.
//
// 사용 예:
//   Array<AssetId> before(allocator);              // 지금 열린 패키지
//   uint64 opens = 0;
//   EditorDependencyOpener opener(packages, opens);
//   const SoundGraphReferenceContext context{.registry = &packages.Registry(),
//                                            .access = packages.Access(),
//                                            .opener = &opener,
//                                            .index = packages.Index()};
//   SoundGraphPatchSources patches(allocator);
//   nodegraph::GraphDiagnosticList diagnostics(allocator);
//   auto checked = GatherSoundGraphPatches(context, asset, patches);
//   if (checked) {
//       checked = CheckSoundGraphDocument(context, nodes, asset, patches, diagnostics);
//   }
//   (void)packages.CloseTemporary(before.View());
//
// 스레드: 에셋 객체 Registry의 소유 스레드다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::soundgraph {

class SoundGraphNodeRegistry;
class SoundGraphPatchSources;

// asset(SoundGraph나 SoundGraphPatch)의 문서가 부르는 Patch를 중첩까지 patches에 더한다. 패키지는
// context.opener가 열고 부르는 쪽이 닫는다. 오류: registry·opener가 null이면 InvalidArgument,
// asset이 두 형식이 아니면 TypeMismatch, 그 밖은 SoundGraphPatchSources::Gather와 같다.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
GatherSoundGraphPatches(const SoundGraphReferenceContext& context, ObjectHandle asset,
                        SoundGraphPatchSources& patches) noexcept;

// asset의 문서를 컴파일해 진단을 diagnostics 끝에 더한다. SoundGraph는 CompileSoundGraph,
// SoundGraphPatch는 CheckSoundGraphPatch로 본다. 문서에 오류가 있어도 성공한다(진단이 말한다).
// context.index에 없거나 형식이 다른 에셋은 그 노드의 진단(UnresolvedClip 등)이 된다. 패키지를 열지
// 않는다. 오류(검사를 끝내지 못함): registry·index가 null이면 InvalidArgument, asset 조회 오류,
// Record 손상, 컴파일의 문서 오류 밖 오류, 할당 실패.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
CheckSoundGraphDocument(const SoundGraphReferenceContext& context,
                        const SoundGraphNodeRegistry& nodes, ObjectHandle asset,
                        const SoundGraphPatchSources& patches,
                        nodegraph::GraphDiagnosticList& diagnostics) noexcept;

} // namespace rocks::soundgraph

#endif // ROCKS_WITH_EDITOR_DATA
