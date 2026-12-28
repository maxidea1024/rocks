#pragma once

#include <AnimationGraph/AnimationReference.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

// 에셋의 참조 배열을 문서에 맞춘다(Docs/Design/AnimationGraph 13.10절). 문서는 에셋을 Guid로 적고,
// 프로그램은 AnimationGraph의 배열(clips, blends, curves, graphs)을 번호로 가리킨다. 배열은
// 문서에서 나오는 값이므로 여기 함수는 패키지를 바뀐 것으로 표시하지 않고 편집 기록에도 남기지
// 않는다.
namespace rocks {

class AnimationGraph;
class AnimationGraphCatalog;
class AssetIndex;
class CookDependencyOpener;
class ObjectRegistry;
struct AssetDiagnostic;

// 문서의 모든 노드가 가리키는 에셋을 out에 모은다. 결과에 이어지지 않은 노드의 것도 넣는다. 종류
// 순이고, 종류 안에서는 id 순이며, 겹치지 않는다. out은 먼저 비운다.
//
// 모르는 종류, 다른 버전, 읽을 수 없는 속성의 노드가 있으면 complete가 거짓이다. 그 노드의 에셋은
// 알 수 없다.
//
// 오류: 할당 실패.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
CollectAnimationGraphReferences(const nodegraph::GraphDocument& document,
                                const AnimationGraphCatalog& catalog,
                                const nodegraph::NodeTypeRegistry& registry, Allocator& allocator,
                                Array<AnimationReference>& out, bool& complete) noexcept;

// node 하나가 가리키는 에셋을 out에 모은다. 순서와 겹침은 위와 같다. out은 먼저 비운다. 편집기가
// 노드에서 에셋을 열 때 쓴다.
//
// 에셋을 알 수 없는 노드(모르는 종류, 다른 버전, 읽을 수 없는 속성)면 거짓이고 out은 비어 있다.
// 재경유 같은 공용 노드는 이 카탈로그의 종류가 아니므로 역시 거짓이다.
// 참이고 비어 있으면 에셋을 쓰지 않거나 아직 고르지 않은 노드다.
//
// 사용 예:
//   Array<AnimationReference> assets(allocator);
//   auto known = CollectAnimationNodeReferences(node, nodes.Catalog(), allocator, assets);
//   if (known && known.Value() && assets.Size() == 1) { open(AssetId{assets[0].asset}); }
//
// 오류: 할당 실패.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<bool>
CollectAnimationNodeReferences(const nodegraph::GraphNode& node,
                               const AnimationGraphCatalog& catalog, Allocator& allocator,
                               Array<AnimationReference>& out) noexcept;

#if ROCKS_WITH_EDITOR_DATA

// 맞춤이 쓰는 것이다.
struct AnimationGraphReferenceContext {
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access;
    // 에셋의 패키지를 연다. 연 패키지는 부르는 쪽이 닫는다.
    CookDependencyOpener* opener = nullptr;
    const AnimationGraphCatalog* catalog = nullptr;
    const nodegraph::NodeTypeRegistry* nodes = nullptr;
    // 실패의 까닭을 받는다. 없어도 된다.
    AssetDiagnostic* failure = nullptr;
};

// graph의 배열을 문서에 맞춘다. 편집기가 저장하기 전에 부른다. 배열이 바뀌면 프로그램을 비우고
// changed를 켠다. 다시 컴파일해야 한다.
//
// 없는 에셋과 형식이 다른 에셋은 넣지 않는다. 그 노드는 컴파일이 진단한다. 문서에 모르는 노드가
// 있으면 배열에 있던 에셋을 빼지 않는다. 게임 모듈 없이 저장해도 그 노드의 에셋을 잃지 않는다.
//
// 사용 예:
//   uint64 opens = 0;
//   EditorDependencyOpener opener(packages, opens);
//   bool changed = false;
//   auto synced = SyncAnimationGraphReferences({.registry = &packages.Registry(),
//                                               .access = packages.Access(),
//                                               .opener = &opener,
//                                               .catalog = &nodes.Catalog(),
//                                               .nodes = &nodes.Registry()},
//                                              graph, changed);
//
// 오류: context가 비었음 InvalidArgument, graph를 찾지 못함, 패키지를 열지 못함(손상, IO), 참조와
// 할당의 오류. 패키지를 여는 데까지의 오류에서는 배열이 그대로다.
// 스레드: registry의 소유 스레드.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
SyncAnimationGraphReferences(const AnimationGraphReferenceContext& context, ObjectHandle graph,
                             bool& changed) noexcept;

// graph의 배열이 문서가 가리키는 에셋을 모두 담는지다. 남는 것은 괜찮다. 빠졌으면 거짓이고 처음
// 빠진 에셋을 missing에 적는다. index가 있으면 색인에 없거나 형식이 다른 에셋은 세지 않는다. 다시
// 저장해도 배열에 들어가지 않기 때문이다.
//
// 오류: 할당 실패.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<bool>
AnimationGraphReferencesInSync(ObjectRegistry& registry, const ObjectAccessContext& access,
                               const AnimationGraph& graph, const AnimationGraphCatalog& catalog,
                               const nodegraph::NodeTypeRegistry& nodes, const AssetIndex* index,
                               AssetId& missing) noexcept;

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
