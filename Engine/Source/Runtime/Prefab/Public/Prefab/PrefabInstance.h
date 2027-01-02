#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabOverrideIssue.h>

// 추적 프리팹 인스턴스 장부다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.5절 PF5c). tracked
// spawn은 인스턴스마다 항목 하나(PrefabInstanceRecord)를 PrefabWorld에 남겨 "이 Actor가 어느
// 인스턴스인가", "인스턴스의 노드 g는 어느 객체인가", "그 인스턴스의 override 집합·원점은
// 무엇인가"에 답한다. 추적하지 않는 spawn은 아무것도 남기지 않는다.
//
// 사용 예(편집기 — 추적 spawn 뒤 노드 조회):
//   SpawnPrefabParams params;
//   params.level = world.PersistentLevel();
//   params.tracked = true;
//   auto spawned = SpawnPrefabArchetype(prefabs, archetype, params);
//   auto light = FindPrefabNode(prefabs, spawned.Value().instance, lightNodeGuid);
namespace rocks {

class PrefabArchetype;
class PrefabWorld;

// 추적 인스턴스 id다. slot = 인스턴스 표 자리 + 1(0 = 없음), generation은 자리를 다시 쓸 때마다
// 오른다(낡은 id는 찾지 못한다). 값 형식이다.
struct PrefabInstanceId {
    uint32 slot = 0;
    uint32 generation = 0;

    // 추적 spawn이 준 id인지다(낡았을 수는 있다 — PrefabWorld::FindInstance로 본다).
    bool IsValid() const noexcept {
        return slot != 0;
    }

    friend bool operator==(const PrefabInstanceId&, const PrefabInstanceId&) = default;
};

// 추가 노드 하나의 spawn 대응이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.6.3절 — 수집 입력).
// handle은 만들지 않았으면(부모 없음·고아) null이다.
struct PrefabSpawnedNode {
    ObjectHandle handle;
    Guid node;
};

// 추적 인스턴스 하나의 항목이다(읽기 전용 — PrefabWorld::FindInstance). spawn이 채우고 마지막
// Actor가 World 레코드에서 지워지면 사라진다.
struct PrefabInstanceRecord {
    explicit PrefabInstanceRecord(Allocator& allocator) noexcept
        : entityFrame(allocator), overrides(allocator), nodes(allocator), added(allocator),
          actors(allocator), unapplied(allocator), lostNodes(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          label(allocator)
#endif
    {
    }

    PrefabInstanceRecord(const PrefabInstanceRecord&) = delete;
    PrefabInstanceRecord& operator=(const PrefabInstanceRecord&) = delete;

    // 인스턴스 Guid다(레벨 지역 값 — 파생 Entity ID의 입력, 배치 기록이 저장하는 값).
    Guid instanceGuid;
    // 파생 틀이다(SpawnPrefabParams::entityFrame의 사본 — 비면 [instanceGuid], 배치 기록이
    // 저장하는 값, Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O2). 노드 Entity는
    // PrefabInstanceEntity(instanceGuid, entityFrame, e)다.
    Array<Guid> entityFrame;
    // 구운 레벨 인스턴스 Guid다(SpawnPrefabParams::levelInstanceGuid의 사본 — 보통 빈 값,
    // Docs/Design/WorldStreaming 3.8절 9).
    Guid levelInstanceGuid;
    // World 안 열쇠다(PrefabInstanceKey(levelInstanceGuid 또는 Level의 레벨 인스턴스 Guid,
    // instanceGuid) — PrefabWorld 안에서 하나, FindInstanceByGuid의 값).
    Guid key;
    // 원형 에셋과 해석 키다.
    AssetId asset{};
    ContentHash resolvedRevision{};
    // 해석된 원형이다(노드 표 조회 — 불변이고 캐시와 공유한다).
    SharedPtr<const PrefabArchetype> archetype;
    // 인스턴스가 들어간 Level이다.
    ObjectHandle level;
    // 인스턴스 원점이다(최상위 root 앵커 값 — attachParent가 있으면 그 기준,
    // SetPrefabInstanceTransform이 바꾼다).
    Transform transform;
    ObjectHandle attachParent;
    // spawn에 준 override 집합의 사본이다(없었으면 빈 집합 — 편집기 배치 동기화도 바꾸지 않는다,
    // Docs/Design/Prefab 14.7절 PF5e2).
    PrefabOverrideSet overrides;
    // 원형 노드 순서의 handle이다(지운 노드·그 Outer 자손·만들지 않은 노드는 null).
    Array<ObjectHandle> nodes;
    // 추가 노드 대응이다(overrides.added 순서 — 만들지 않은 노드는 null handle).
    Array<PrefabSpawnedNode> added;
    // 인스턴스의 Actor다(실효 루트 — PrefabSpawnResult::actors와 같다).
    Array<ObjectHandle> actors;
    // spawn이 적용하지 못한 overrides 항목이다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.6절 —
    // 진단 PrefabOverrideOrphaned·PrefabOverrideTypeMismatch·PrefabOverrideNeedsReview·
    // PrefabAddedNodeParentMissing을 받은 항목, (kind, entry) 순·중복 없음). 수집이 이 항목을 옛
    // 주소 그대로 다음 집합에 옮긴다(PF7a1b). 비어 있으면 모든 항목을 적용했다.
    Array<PrefabOverrideEntryRef> unapplied;
    // 스크립트 재생성이 잃은 원형 노드 번호다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.79절
    // c6b-D3 — 새 revision이 지운 선언 부분·다시 만들지 못한 Actor의 노드, 오름차순·중복 없음). 그
    // 노드의 nodes는 null이다. 수집은 이 노드를 삭제로 적지 않고, 그 노드를 가리키는 override는
    // unapplied에 있어 옛 주소째 옮긴다(사용자가 지운 노드가 아니다). 다시 spawn하면 빈다.
    Array<uint32> lostNodes;
    // 재생성 listener가 잃은 노드의 override를 unapplied에 다 넣지 못했다(할당 실패 — Error 로그).
    // 수집은 이 인스턴스를 거부한다(고아 override를 조용히 잃지 않는다). 다시 spawn하면 풀린다.
    bool unappliedIncomplete = false;
    // 아직 World 레코드에 있는 Actor 수다(0이 되면 항목이 사라진다).
    uint32 liveActors = 0;
#if ROCKS_WITH_EDITOR_DATA
    // 편집기에 보이는 이름과 레벨 폴더다(PrefabPlacement::label·folderId — 수집이 그대로 옮긴다).
    String label;
    Guid folderId;
#endif
};

// 추적 인스턴스 instance의 노드 node(NodeGuid — 원형 노드, 추가 노드, 또는 집합 항목이 없는 추가
// Object 노드 G의 선언 subobject PrefabSubobjectNodeGuid(G, id) — 펼친 원형 노드와 같은 값,
// Docs/Design/Prefab 15.29.11절)가 World 안에서 갖는 객체다. Game 스레드에서 부른다. 할당하지
// 않는다(선언 subobject 이름은 ASCII 필드 이름이다).
//
// 오류: 추적하지 않은 spawn의 id(무효) Unsupported(PrefabNodeLookupUntracked 로그), 낡은 id
// StaleHandle, 모르는 NodeGuid·지운 노드·만들지 않은 노드 NotFound, 그 객체가 회수됨 StaleHandle,
// 파괴됨·회수 전 파괴 요청(Registry DestroyRequested — 예: Settle 뒤 아직 회수되지 않은 지운 Actor)
// Destroyed, 파괴 대기 Actor·Component Destroyed(World 상태 — Actor·Component가 아닌 Inner 객체의
// 소유 Actor 파괴 대기는 보지 않는다, 수집 IsLive와 같다).
//
// 사용 예:
//   auto node = FindPrefabNode(prefabs, id, archetype->NodeInfo()[2].node);
//   if (node) { use(node.Value()); }
// 추적 인스턴스 instance를 transform으로 옮긴다(배치 이동 — Docs/Design/Prefab 14.6절). 살아 있는
// 인스턴스 Actor의 앵커 있는 root component마다 앵커를 바꾸고(자손은 dirty 전파로 따라온다) 항목
// transform을 갱신한다. 부착을 바꿔 앵커가 지워진 root·파괴 대기 root는 옮기지 않는다. 모든 root를
// 먼저 검사하고 바꾼다(World::SetComponentAnchors). Game 스레드에서 부른다.
//
// 오류: 무효 Transform InvalidArgument, 추적하지 않은 spawn의 id Unsupported, 낡은 id StaleHandle,
// root의 Mobility 위반(시작한 게임 World의 Static·Stationary) InvalidArgument, 할당 실패
// OutOfMemory — 실패하면 아무 root도 바뀌지 않고 통지도 없다.
//
// 사용 예:
//   Transform at = record->transform;
//   at.translation.x += 50.0;
//   if (auto moved = SetPrefabInstanceTransform(prefabs, id, at); !moved) { return moved; }
ROCKS_PREFAB_API Result<void> SetPrefabInstanceTransform(PrefabWorld& prefabs,
                                                         PrefabInstanceId instance,
                                                         const Transform& transform) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// 추적 항목의 편집기 이름과 레벨 폴더를 바꾼다(PrefabInstanceRecord::label·folderId — 다음 수집이
// 배치에 적는다). Actor는 바꾸지 않는다. Game 스레드에서 부른다.
//
// 오류: 추적하지 않은 spawn의 id Unsupported, 낡은 id StaleHandle, 할당 실패 OutOfMemory. 실패하면
// 아무것도 바뀌지 않는다.
//
// 사용 예:
//   if (auto set = SetPrefabInstanceListing(prefabs, id, "North gate", folder); !set) {
//       return set;
//   }
ROCKS_PREFAB_API Result<void> SetPrefabInstanceListing(PrefabWorld& prefabs,
                                                       PrefabInstanceId instance, StringView label,
                                                       const Guid& folder) noexcept;
#endif

ROCKS_PREFAB_API Result<ObjectHandle>
FindPrefabNode(const PrefabWorld& prefabs, PrefabInstanceId instance, const Guid& node) noexcept;

// 추적 인스턴스 instance에서 원형 노드 주소 address(중첩 경로 + NodeGuid — Docs/Design/Prefab
// 15.27절)의 객체다. 빈 경로면 위 Guid 판과 같다(추가 노드 포함). 경로가 있으면 펼친 원형의 노드만
// 찾는다(추가 노드는 빈 경로다). 오류는 위 Guid 판과 같다(경로가 원형에 없으면 NotFound).
//
// 사용 예:
//   PrefabNodeAddress address(allocator);
//   (void)address.instancePath.TryPushBack(nestedGuid);
//   address.node = leafNodeGuid;
//   auto node = FindPrefabNode(prefabs, id, address);
ROCKS_PREFAB_API Result<ObjectHandle> FindPrefabNode(const PrefabWorld& prefabs,
                                                     PrefabInstanceId instance,
                                                     const PrefabNodeAddress& address) noexcept;

// 경로와 NodeGuid로 찾는 판이다(주소 판이 부른다 — 오류는 같다).
ROCKS_PREFAB_API Result<ObjectHandle> FindPrefabNode(const PrefabWorld& prefabs,
                                                     PrefabInstanceId instance,
                                                     Span<const Guid> path,
                                                     const Guid& node) noexcept;

} // namespace rocks
