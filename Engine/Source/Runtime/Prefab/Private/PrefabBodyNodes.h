#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ClassDefaults.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabBody.h>

// 노드 집합을 호출자가 정하는 프리팹 본문 인코딩이다(Docs/Design/Prefab 15.16절 PF6c1 — 펼치기가
// 펼친 노드를 그 순서로 인코딩한다).
namespace rocks {

// nodes(Outer가 앞 — 어기면 graph 오류)를 그 순서 그대로 configuration 구성의 본문으로 인코딩하고
// nodeInfo를 노드 정보로 담는다. nodeEntities는 노드마다 기대 주소
// Entity(PrefabArchetype::NodeEntity가 될 값)이고 Actor 노드의 entityGuid가 그와 같아야
// 한다(Actor가 아닌 노드 자리는 보지 않는다). EncodePrefabBody와 같은 저장 가능 검사·집합 밖 참조
// 거부·집합 안 Actor entity가 아닌 SoftEntityId 거부·노드 수 한도를 쓰고, NodeGuid 계산·유일 검사는
// 하지 않는다 (펼친 본문은 층마다 같은 NodeGuid를 가질 수 있다 — 주소 유일은
// FinishPrefabArchetype이 본다). 소유 스레드 전용이다. failure는 들어올 때 비운다.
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
// InvalidArgument·PrefabNodeTableMismatch와 Error 로그, EncodeWorldBody의 오류, 할당 실패.
//
// 시험이 직접 부르므로 내보낸다(공개 헤더에는 없다).
ROCKS_PREFAB_API Result<void>
EncodePrefabNodes(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                  const ObjectAccessContext& access, ClassDefaultsConfiguration configuration,
                  Span<const ObjectHandle> nodes, Span<const PrefabNodeInfo> nodeInfo,
                  Span<const Guid> nodeEntities, PrefabBodyEncodeResult& out,
                  AssetDiagnostic* failure) noexcept;

} // namespace rocks
