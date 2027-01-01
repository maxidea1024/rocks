#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ClassDefaults.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>

// 노드 집합을 호출자가 정하는 프리팹 본문 인코딩이다(Docs/Design/Prefab 15.16절 PF6c1 — 펼치기가
// 펼친 노드를 그 순서로 인코딩한다).
namespace rocks {

// path가 SceneComponent의 부착 부모(attachParent)인지다. 그 값은 부착이 정하므로 참조로 잇지
// 않는다.
bool IsAttachParentPath(Span<const PathStep> path) noexcept;

// 쿠킹이 뺀 노드다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C5 4 — EditorOnly 노드와 그 Outer
// 아래). handles는 ObjectHandleLess 순, entities는 뺀 노드의 주소 Entity(GuidLess 순)다.
// 가리키는 값이 인코딩 동안 살아 있어야 한다.
struct PrefabOmittedNodes {
    Span<const ObjectHandle> handles;
    Span<const Guid> entities;
};

// nodes(Outer가 앞 — 어기면 graph 오류)를 그 순서 그대로 configuration 구성의 본문으로 인코딩하고
// nodeInfo를 노드 정보로 담는다. nodeEntities는 노드마다 기대 주소
// Entity(PrefabArchetype::NodeEntity가 될 값)이고 Actor 노드의 entityGuid가 그와 같아야
// 한다(Actor가 아닌 노드 자리는 보지 않는다). EncodePrefabBody와 같은 저장 가능 검사·집합 밖 참조
// 거부·집합 안 Actor entity가 아닌 SoftEntityId 거부·노드 수 한도를 쓰고, NodeGuid 계산·유일 검사는
// 하지 않는다 (펼친 본문은 층마다 같은 NodeGuid를 가질 수 있다 — 주소 유일은
// FinishPrefabArchetype이 본다). 소유 스레드 전용이다. failure는 들어올 때 비운다.
//
// omitted(쿠킹 — null이면 없음)가 있으면 집합 밖 참조 가운데 omitted.handles 대상은 weak면 null로
// 쓰고, 강한 참조면 계약 위반이다(쿠킹 검증이 먼저 막는다). omitted.entities를 가리키는
// SoftEntityId 값은 빈 값으로 쓴다(뺀 Actor는 게임에 없다 — weak와 같다).
//
// 사용 예(펼치기 — Commit한 임시 Registry):
//   PrefabBodyEncodeResult encoded(allocator);
//   auto done = EncodePrefabNodes(allocator, registry, types, access, configuration,
//                                 nodes.View(), nodeInfo.View(), entities.View(), encoded,
//                                 failure);
//
// 오류(failure 진단): nodeInfo·nodeEntities와 nodes 길이 다름 InvalidArgument와 Error 로그, Actor
// entityGuid가 nodeEntities와 다름 InvalidArgument와 Error 로그, 노드 수 >
// MaxPrefabNodes CapacityExceeded·PrefabNodeLimit, 저장 불가 노드 Unsupported·
// PrefabUnsaveableNode, 집합 밖 참조·Entity PrefabExternalReference, Required null
// InvalidArgument와 Error 로그(노드 번호·필드), NodeTable의 종류·SubobjectGuid가 nodeInfo와 다름
// InvalidArgument·PrefabNodeTableMismatch와 Error 로그, omitted 대상 강한 참조 InvalidArgument와
// Error 로그(노드 번호·필드), EncodeWorldBody의 오류, 할당 실패.
//
// 시험이 직접 부르므로 내보낸다(공개 헤더에는 없다).
ROCKS_PREFAB_API Result<void>
EncodePrefabNodes(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                  const ObjectAccessContext& access, ClassDefaultsConfiguration configuration,
                  Span<const ObjectHandle> nodes, Span<const PrefabNodeInfo> nodeInfo,
                  Span<const Guid> nodeEntities, PrefabBodyEncodeResult& out,
                  AssetDiagnostic* failure, const PrefabOmittedNodes* omitted = nullptr) noexcept;

// 같은 원형의 다른 부분 그래프다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E3·E4 —
// 그래프 하나를 인코딩할 때 집합 밖 대상 가운데 import로 쓸 노드). 가리키는 값이 인코딩 동안 살아
// 있어야 한다.
struct PrefabGraphPeers {
    // 원형 전체 노드 handle → 원형 노드 번호다.
    const HashMap<ObjectHandle, uint32>* nodes = nullptr;
    // 원형 전체 Actor 노드의 entityGuid다(GuidLess 순 — 다른 그래프 Actor를 가리키는 SoftEntityId
    // 허용).
    Span<const Guid> actorEntities;
};

// nodes를 graphStarts가 정한 이어진 구간(그래프 g = [graphStarts[g], 다음 시작 또는 끝))마다 따로
// 인코딩한다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E3·E4). 그래프가 하나면
// EncodePrefabNodes와 같은 byte이고 import가 없다. 둘 이상이면 다른 그래프 노드를 가리키는 강한
// 참조는 import(Admit Import)이고 weak 값은 weak Import 정책으로 import다(저장 때 회수된 weak
// 대상은 PrefabGraphImportNone, 살아 있는 원형 밖 weak 대상은 그래프 하나일 때처럼 거부 —
// PrefabExternalReference). SoftEntityId는 모든 그래프의 Actor entity를 가리킬 수 있다. 그
// 밖의 검사는 그래프마다 EncodePrefabNodes와 같다(노드 정보·Entity는 그 구간을 넘긴다). out은
// 들어올 때 비우고 그래프마다 body·firstNode·nodeCount·types·subobjects·imports를
// 채운다(judged·importTypes는 호출자·원형 마무리 몫). 소유 스레드 전용이다. failure는 들어올 때
// 비운다.
//
// omitted(쿠킹 — null이면 없음)는 그래프마다 EncodePrefabNodes와 같게 쓴다. 여러 그래프면 weak
// Import 정책이 hook에 묻지 않으므로 omitted.handles 대상 weak import는 PrefabGraphImportNone이다
// (16.38.1절 E7 — 그래프 하나일 때 null로 쓰는 것과 같은 결과). softUses가 있으면 들어올 때 비우고
// 그래프마다 나온 Soft 쓰임을 MergeWorldBodySoftUses로 합친다(실패하면 빈다). classUses(본문 값이
// 고른 클래스)도 같다(TypeId 순·중복 없음). profileId(쿠킹 — 대상 프로파일 id)를 주면 플랫폼별 값을
// 그 프로파일의 값으로 쓴다(WorldBodyEncodeOptions::profileId). allowEmptyRequired면 빈 필수 필드를
// 거부하지 않는다(층 원형이 EmptiedRequired인 Editor 펼치기만 켠다).
//
// 사용 예(펼치기 — 노드 순서를 그래프 순으로 놓은 뒤):
//   Array<PrefabArchetypeGraph> graphs(allocator);
//   auto done = EncodePrefabGraphs(allocator, registry, types, access, configuration, nodes.View(),
//                                  nodeInfo.View(), entities.View(), starts.View(), graphs,
//                                  failure);
//
// 오류(failure 진단): graphStarts 모양 위반(비었음·0에서 시작하지 않음·늘지 않음·범위 밖) 또는
// nodeInfo·nodeEntities 길이 다름 InvalidArgument와 Error 로그, 살아 있는 원형 밖 weak 대상(omitted
// 제외) InvalidArgument·PrefabExternalReference와 Error 로그, 그래프마다 EncodePrefabNodes의 오류,
// 할당 실패.
//
// 시험이 직접 부르므로 내보낸다(공개 헤더에는 없다).
ROCKS_PREFAB_API Result<void>
EncodePrefabGraphs(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                   const ObjectAccessContext& access, ClassDefaultsConfiguration configuration,
                   Span<const ObjectHandle> nodes, Span<const PrefabNodeInfo> nodeInfo,
                   Span<const Guid> nodeEntities, Span<const uint32> graphStarts,
                   Array<PrefabArchetypeGraph>& out, AssetDiagnostic* failure,
                   const PrefabOmittedNodes* omitted = nullptr,
                   Array<WorldBodySoftUse>* softUses = nullptr, Array<TypeId>* classUses = nullptr,
                   StringView profileId = {}, bool allowEmptyRequired = false) noexcept;

// 사라진 선언 부분 없이 다시 올린 본문의 nodes(Outer가 앞)를 Editor 본문 하나로 다시 쓴다(Docs/
// Design/Prefab/39-VanishedSubobjects.ko.md 16.46.6절). known은 앞쪽 노드의 저장된 노드 정보이고,
// 그 뒤의 노드는 클래스에 새로 생긴 선언 부분이라 노드 정보를 만든다. 빈 필수 필드와 본문 밖
// Actor를 가리키는 SoftEntityId를 거부하지 않는다. 소유 스레드 전용이다. failure는 들어올 때
// 비운다.
//
// 오류: known이 nodes보다 김, 뒤쪽 노드가 선언 부분이 아님 InvalidArgument(Error 로그), 그 밖은
// EncodePrefabNodes와 같다.
Result<void> EncodeRefreshedPrefabBody(Allocator& allocator, ObjectRegistry& objects,
                                       TypeRegistry& types, const ObjectAccessContext& access,
                                       Span<const ObjectHandle> nodes,
                                       Span<const PrefabNodeInfo> known,
                                       PrefabBodyEncodeResult& out,
                                       AssetDiagnostic* failure) noexcept;

} // namespace rocks
