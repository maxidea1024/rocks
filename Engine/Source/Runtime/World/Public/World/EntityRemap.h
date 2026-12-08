#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

// Entity ID 다시 매기기다(Docs/Design/LevelPackage/06-World.ko.md 6.10절 LP7w, LP-W15). 레벨 에셋
// 복제(LP7 — 결정적: DeriveGuid(World::DuplicatedEntityDomain, 새 AssetId, 옛 값))와 메모리 그래프
// 복제(WE1b ReissueEntityGuids — 무작위)가 같은 함수를 쓰고 새 값을 고르는 callback만 다르다.
// 붙여넣기 그래프에는 Level이 없으므로 노드 목록을 받는다.
//
// 사용 예(레벨 복제 hook — 임시 Registry에 해석한 본문):
//   EntityRemapCallbacks callbacks;
//   callbacks.issue = [](void* user, Guid old) noexcept -> Result<Guid> {
//       return DeriveGuid(World::DuplicatedEntityDomain, *static_cast<AssetId*>(user), old);
//   };
//   callbacks.user = &newAsset;
//   Array<EntityRemap> issued(allocator);
//   auto remapped = RemapEntities(registry, types, access, nodes, callbacks, issued);
//
// 스레드: registry 소유 스레드 전용이다.
namespace rocks {

class ObjectRegistry;
class TypeLease;
class TypeRegistry;
struct ObjectAccessContext;

// 옛 Entity ID → 새 값 하나다.
struct EntityRemap {
    Guid from;
    Guid to;
};

// 새 값을 고르는 callback이다(Core에 FunctionRef가 없어 함수 포인터 + user — 6.10절 꼴과 같은 뜻).
struct EntityRemapCallbacks {
    // Actor entityGuid·프리팹 배치 instanceGuid의 새 값을 고른다(빈 Guid면 InvalidArgument).
    Result<Guid> (*issue)(void* user, Guid old) noexcept = nullptr;
    // 배치 대응표(옛 instanceGuid → 새 값)를 받아 펼친 프리팹 노드의 파생 값 대응표(4.2절 4단계)를
    // out에 더한다. null이면 더하지 않는다(프리팹 배치가 없는 그래프). to가 빈 Guid인 항목은 "그
    // 값을 지운다"다(프리팹 spawn의 삭제 Actor — Docs/Design/Prefab/10-Pf4Override.ko.md 13.6.2절):
    // 대상 유일 검사에서 빠지고 SoftEntityId 값을 빈 Guid로 쓴다.
    Result<void> (*deriveExpanded)(void* user, Span<const EntityRemap> placements,
                                   Array<EntityRemap>& out) noexcept = nullptr;
    // SoftEntityId 값 하나를 빈 Guid로 썼다(to가 빈 Guid인 대응 — node는 그 값을 담은 객체의
    // nodes 위치, object는 그 객체, from은 옛 값). null이면 부르지 않는다. 실패하면 그 오류로
    // 끝난다.
    Result<void> (*cleared)(void* user, usize node, ObjectHandle object,
                            Guid from) noexcept = nullptr;
    void* user = nullptr;
};

// 편입하지 않은 nodes(Editor 구성의 저장 노드 — Level 본문 또는 붙여넣기 묶음)에서 Actor
// entityGuid를 새 값으로 바꾸고, 대응표(Actor·배치·펼친 노드 파생 값)로 같은 그래프 값인
// SoftEntityId 필드를 고친다(struct 멤버·배열·StaticArray·Map 값·Optional·InstancedStruct 안 포함 —
// 리플렉션 경로로 찾는다). 대응표에 없는 값(다른 Level의 Entity ID)은 그대로다. issued에 대응표를
// 담는다(from Guid 정렬). 빈 entityGuid의 Actor는 바꾸지 않는다. nodes의 null 자리(그래프가
// 건너뛴 노드)는 건너뛴다.
//
// 오류: World에 편입한 Actor가 nodes에 있음 InvalidArgument(World 색인이 낡는다), issue 없음·새
// 값이 빈 Guid·대응표 안 from 또는 to 겹침 InvalidArgument(그때는 아무것도 바꾸지 않는다), 경로
// 읽기·쓰기 오류(ReadOnly SoftEntityId 필드 Unsupported 등 — 그때까지 바꾼 값은 되돌리지 않는다:
// 호출자는 버릴 사본에서 부른다), callback 오류, 할당 실패.
// type(클래스) 값 안에 SoftEntityId 값이 있을 수 있는지다(RemapEntities가 고치는 위치와 같은 범위 —
// 필드·struct 멤버·배열·StaticArray·Map 값·Optional 안, 경로 깊이 한도까지). InstancedStruct 필드는
// 내용 타입이 값마다 달라 참이다. 거짓이면 그 타입 객체에 RemapEntities가 고칠 값이 없다 —
// 프리팹 원형이 해석 때 한 번 판정해 spawn마다 다시 매기기를 건너뛴다(Docs/Design/Prefab 12.4절).
// 할당하지 않는다. 어느 스레드에서나 부른다(lease가 사는 동안).
//
// 사용 예:
//   const bool remap = MayHoldSoftEntityIds(lease);
ROCKS_WORLD_API bool MayHoldSoftEntityIds(const TypeLease& type) noexcept;

ROCKS_WORLD_API Result<void> RemapEntities(ObjectRegistry& registry, TypeRegistry& types,
                                           const ObjectAccessContext& access,
                                           Span<const ObjectHandle> nodes,
                                           const EntityRemapCallbacks& callbacks,
                                           Array<EntityRemap>& issued) noexcept;

} // namespace rocks
