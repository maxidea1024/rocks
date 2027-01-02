#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectHandle.h>

// Entity ID 다시 매기기다(Docs/Design/LevelPackage/06-World.ko.md 6.10절 LP7w, LP-W15). 레벨 에셋
// 복제(LP7 — 결정적: DeriveGuid(World::DuplicatedEntityDomain, 새 AssetId, 옛 값))와 메모리 그래프
// 복제(WE1b ReissueEntityGuids — 무작위)가 같은 함수를 쓰고 새 값을 고르는 callback만 다르다.
// 붙여넣기 그래프에는 Level이 없으므로 노드 목록을 받는다. Level 노드의 배치 기록 원소(프리팹 배치
// 등 — 원소 타입은 World가 모른다)는 원소 타입별 hook(EntityRemapPlacementHook)이 인스턴스 Guid를
// 다시 발급하고 펼친 노드 파생 값 대응을 더한다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절).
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

class ConstructionContext;
class ObjectRegistry;
class DetachedValue;
class TypeLease;
class TypeRegistry;
struct ObjectAccessContext;

// 옛 Entity ID → 새 값 하나다.
struct EntityRemap {
    Guid from;
    Guid to;
};

// 배치 원소가 가리키는 에셋(원형)의 대표 객체를 찾는 곳이다(14.9절 — 레벨 복제는 원본 레벨이 연
// Hard 의존). 다시 매기는 Registry와 다른 Registry(원본 패키지 집합)다. find 오류: 없으면 NotFound.
struct EntityRemapAssets {
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    Result<ObjectHandle> (*find)(void* user, AssetId asset) noexcept = nullptr;
    // 복제가 Soft 값 asset을 바꿀 id다(원본 → 사본 표 — 바꾸지 않으면 asset 그대로, null이면 바꾸지
    // 않는다). 배치 hook apply가 원소 안 wire payload의 Soft 값에 쓴다(리플렉션 인코딩은 그 안을
    // 보지 못한다 — Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G5).
    AssetId (*softAsset)(void* user, AssetId asset) noexcept = nullptr;
    void* user = nullptr;
    // 복제 사본 id다(null이면 바꾸지 않는다). 배치 hook apply가 원소 안 wire payload의 에셋
    // 문구(Localized Text) id를 이 id에서 파생한 값으로 바꾼다(Docs/Design/LevelPackage/
    // 04-CookDuplicateReferences.ko.md 4.2절 LZ5c2a2 — 본문 인코딩의 WorldBodyRewrite::textCopy와
    // 같은 값).
    AssetId textCopy{};
    // 묶음 복제 문맥이다(불투명 — AssetRuntime AssetDuplicateGroup*, World는 그 형식을 모른다).
    // null이면 평범한 복제다. 배치 hook이 묶음 prefab 사본의 기록으로 배치 펼친 값·집합 값·주소·
    // baseRevision을 바꾼다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G9 PA1f3c1).
    void* group = nullptr;
};

// 레벨 인스턴스의 안쪽 레벨을 바깥 레벨에 구울 때의 다시 매기기다(Docs/Design/WorldStreaming 3.8절
// 8·9). 레벨 인스턴스를 별도 Level로 편입했을 때와 같은 Entity ID를 낸다.
struct EntityRemapEmbed {
    // 레벨 인스턴스 Guid다(LevelInstanceActor의 World 안 Entity ID에서 유도한 값 — 빈 값이면
    // InvalidArgument).
    Guid levelInstance;
    // 안쪽 레벨을 놓는 자리다(배치 원소의 Transform에 적용한다).
    Transform levelTransform;
};

// 배치 기록 원소 타입 하나의 다시 매기기 hook이다(14.9절 — 함수 포인터만 두므로 상수로 둔다).
// RemapEntities가 Level 노드의 그 타입 원소마다 부른다. 원소의 리플렉션 SoftEntityId 필드는
// RemapEntities의 리플렉션 훑기가 고친다(apply가 아니다).
struct EntityRemapPlacementHook {
    // 원소의 인스턴스 Guid다(빈 Guid면 그 원소는 다시 매기지 않는다).
    Result<Guid> (*instance)(const InstancedStruct<>& element) noexcept = nullptr;
    // 인스턴스 Guid가 fresh가 될 때 펼친 노드 파생 값 대응(옛 → 새)을 out 끝에 더한다(원소는
    // 바꾸지 않는다). assets는 null일 수 있다. 호출 동안 그 Level의 읽기 borrow가 잡혀 있다 —
    // derive 안에서 그 Level을 쓰기로 Resolve하지 않고, element 참조는 호출 동안만 쓴다(Level
    // 메모리 안 원소다).
    Result<void> (*derive)(const EntityRemapAssets* assets, const InstancedStruct<>& element,
                           Guid fresh, Array<EntityRemap>& out) noexcept = nullptr;
    // 인스턴스 Guid를 fresh로 쓰고, 원소 안에서 리플렉션 값이 아닌 Entity ID(wire payload 등)를
    // table(from 정렬 — Entity 대응표 전부)로 고친다. assets(null 가능)에 softAsset이 있으면 원소
    // 안 wire payload의 Soft 값 asset도 그것으로, textCopy가 있으면 payload의 에셋 문구 id도 그
    // 사본 id에서 파생한 값으로 고친다. 모든 검사 뒤에 부른다(바꾸기 단계 — 손상
    // payload의 CorruptData는 그때까지 쓴 값을 남긴다, RemapEntities 오류 참고).
    Result<void> (*apply)(Allocator& scratch, const EntityRemapAssets* assets,
                          InstancedStruct<>& element, Guid fresh,
                          Span<const EntityRemap> table) noexcept = nullptr;
    // 원소 안 wire payload의 에셋 문구 id 가운데 chosen(GuidLess 엄격 오름차순·null 없음, 하나
    // 이상)에 든 것만 owner에서 파생한 값으로 제자리에서 바꾼다(Docs/Design/Localization 7.3절
    // "LZ5c3e2b1 구현 규칙" — text-fix-ids 제자리 재발급, 인스턴스 Guid·Entity ID·Soft 값은
    // 그대로). 바꾼 Text 값 수를 돌려준다. null이면 그 원소 타입은 에셋 문구를 담지
    // 않는다(건너뛴다). 손상 payload는 CorruptData다(그때까지 바꾼 값은 남는다 — 버릴 사본에서
    // 부른다).
    Result<usize> (*reissueTexts)(Allocator& scratch, InstancedStruct<>& element, AssetId owner,
                                  Span<const Guid> chosen) noexcept = nullptr;
    // 원소를 바깥 레벨에 굽는다(EntityRemapCallbacks::embed를 주면 apply 대신 부른다): 인스턴스
    // Guid와 펼친 노드 파생 방식은 그대로 두고, embed의 레벨 인스턴스 Guid를 원소에 적고, 원소의
    // Transform을 옮기고, 리플렉션 값이 아닌 Entity ID를 table로 고친다. null이면 그 원소 타입은
    // 구울 수 없다(NotFound).
    Result<void> (*embed)(Allocator& scratch, InstancedStruct<>& element,
                          const EntityRemapEmbed& embed,
                          Span<const EntityRemap> table) noexcept = nullptr;
    // 구운 원소가 든 레벨 인스턴스 Guid다(embed가 적은 값 — 굽지 않은 원소는 빈 Guid). 쿠킹이 같은
    // 안쪽 레벨을 두 번 구운 배치를 가른다. embed가 있으면 이것도 둔다.
    Result<Guid> (*embeddedIn)(const InstancedStruct<>& element) noexcept = nullptr;
};

// 새 값을 고르는 callback이다(Core에 FunctionRef가 없어 함수 포인터 + user — 6.10절 꼴과 같은 뜻).
struct EntityRemapCallbacks {
    // Actor entityGuid·프리팹 배치 instanceGuid의 새 값을 고른다(빈 Guid면 InvalidArgument).
    Result<Guid> (*issue)(void* user, Guid old) noexcept = nullptr;
    // 더할 대응(Actor·배치 파생 값 뒤)을 out에 더한다. null이면 더하지 않는다. to가 빈 Guid인
    // 항목은 "그 값을 지운다"다(프리팹 spawn의 삭제 Actor — Docs/Design/Prefab/10-Pf4Override.ko.md
    // 13.6.2절): 대상 유일 검사에서 빠지고 SoftEntityId 값을 빈 Guid로 쓴다.
    Result<void> (*deriveExpanded)(void* user, Array<EntityRemap>& out) noexcept = nullptr;
    // 배치 원소 인스턴스 Guid의 새 값을 고른다(null이면 issue — 빈 Guid면 InvalidArgument).
    Result<Guid> (*issueInstance)(void* user, Guid old) noexcept = nullptr;
    // 배치 원소 타입의 hook을 찾는다(없으면 null). callback이 null이거나 null을 돌려준 타입의
    // 원소가 Level 노드에 있으면 RemapEntities는 NotFound다(조용히 부딪치는 사본을 만들지 않는다).
    const EntityRemapPlacementHook* (*placement)(void* user, TypeId type) noexcept = nullptr;
    // 배치 hook derive에 넘긴다(null 가능 — 호출 동안 산다).
    const EntityRemapAssets* assets = nullptr;
    // SoftEntityId 값 하나를 빈 Guid로 썼다(to가 빈 Guid인 대응 — node는 그 값을 담은 객체의
    // nodes 위치, object는 그 객체, from은 옛 값). null이면 부르지 않는다. 실패하면 그 오류로
    // 끝난다.
    Result<void> (*cleared)(void* user, usize node, ObjectHandle object,
                            Guid from) noexcept = nullptr;
    void* user = nullptr;
    // 참이면 대응표에 없는 빈 아닌 SoftEntityId 값도 빈 Guid로 쓰고 cleared를 부른다(프리팹 펼치기
    // 끝 검사 — 펼친 Actor가 아닌 Entity를 가리키는 값을 비운다, Docs/Design/Prefab 15.16절).
    // 거짓이면 대응표에 없는 값은 그대로다(다른 Level의 Entity ID).
    bool clearUnmatched = false;
    // 주면 레벨 인스턴스로 굽는다: Actor와 펼친 노드의 새 값이 모두
    // DeriveGuid(World::LevelInstanceEntityDomain, embed->levelInstance, 옛 값)이고, 배치
    // 인스턴스 Guid는 그대로다(배치 원소는 hook의 embed가 고친다). issue·issueInstance는 부르지
    // 않는다(null이어도 된다). 게시 판(RemapEntities)만 받는다.
    const EntityRemapEmbed* embed = nullptr;
};

// type(클래스) 값 안에 SoftEntityId 값이 있을 수 있는지다(RemapEntities가 고치는 위치와 같은 범위 —
// 필드·struct 멤버·배열·StaticArray·Map 값·Optional 안, 경로 깊이 한도까지). InstancedStruct 필드는
// 내용 타입이 값마다 달라 참이다. 거짓이면 그 타입 객체에 RemapEntities가 고칠 값이 없다 —
// 프리팹 원형이 해석 때 한 번 판정해 spawn마다 다시 매기기를 건너뛴다(Docs/Design/Prefab 12.4절).
// 할당하지 않는다. 어느 스레드에서나 부른다(lease가 사는 동안).
//
// 사용 예:
//   const bool remap = MayHoldSoftEntityIds(lease);
ROCKS_WORLD_API bool MayHoldSoftEntityIds(const TypeLease& type) noexcept;

// 게시된 object의 최상위 필드(type의 field번째) 안에 table(from 오름차순, from이 겹치지 않음)이
// 바꿀 SoftEntityId 값이 몇인지 센다. 보는 범위는 RemapEntities와 같다. 아무것도 쓰지 않으므로
// World에 편입한 객체에도 부른다. type은 object의 형이다. 오류: 경로 읽기 오류, 할당 실패.
//
// 사용 예(값을 떼기 전에 바꿀 것이 있는지 본다):
//   auto count = CountEntityIds(registry, access, object, type, index, table);
//   if (count && count.Value() != 0) {
//       CaptureUndoValue(registry, access, object, type.Schema().fields[index].id, box);
//       RemapEntityIds(registry, access, type, index, box, table);   // 상자만 바뀐다
//   }
ROCKS_WORLD_API Result<usize> CountEntityIds(ObjectRegistry& registry,
                                             const ObjectAccessContext& access, ObjectHandle object,
                                             const TypeLease& type, usize field,
                                             Span<const EntityRemap> table) noexcept;

// box(type의 field번째 필드를 떼어 둔 값) 안의 SoftEntityId를 table로 바꾸고 바꾼 수를 돌려준다.
// 객체에는 쓰지 않는다. box는 ReadOnly 쓰기를 받게 된다(DetachedValue::AcceptReadOnlyWrites).
// 오류: 빈 상자나 다른 필드의 상자 InvalidArgument, 경로 연산 오류, 할당 실패(앞서 바꾼 값은
// 남으므로 상자를 버린다).
ROCKS_WORLD_API Result<usize> RemapEntityIds(ObjectRegistry& registry,
                                             const ObjectAccessContext& access,
                                             const TypeLease& type, usize field, DetachedValue& box,
                                             Span<const EntityRemap> table) noexcept;

// 편입하지 않은 nodes(Editor 구성의 저장 노드 — Level 본문 또는 붙여넣기 묶음)에서 Actor
// entityGuid를 새 값으로 바꾸고, Level 노드의 배치 원소 인스턴스 Guid를 원소 타입 hook으로 다시
// 발급한 뒤, 대응표(Actor·펼친 노드 파생 값)로 같은 그래프 값인 SoftEntityId 필드를 고친다(struct
// 멤버·배열·StaticArray·Map 값·Optional·InstancedStruct 안, ReadOnly 자리 포함 — 리플렉션 경로를
// 로드 복원 쓰기 PathRestoreValue로 쓰므로 setter·통지가 없다). 대응표에 없는 값(다른 Level의
// Entity ID)은 그대로다. issued에 Entity 대응표를 담는다(from Guid 정렬 — 배치 인스턴스 Guid는 따로
// 다뤄 담지 않는다). 빈 entityGuid의 Actor·빈 인스턴스 Guid의 원소·빈 원소는 바꾸지 않는다.
// nodes의 null 자리(그래프가 건너뛴 노드)는 건너뛴다.
//
// 오류: World에 편입한 Actor·Level이 nodes에 있음 InvalidArgument(World 색인이 낡는다), issue 없음·
// 새 값이 빈 Guid·대응표 안 from 또는 to 겹침·배치 인스턴스 Guid 겹침 InvalidArgument, hook 없는
// 배치 원소 타입 NotFound(Error 로그 — 이 셋은 아무것도 바꾸지 않는다), 경로 읽기·쓰기 오류와
// apply 오류(손상 payload CorruptData 등 — 바꾸기 단계의 실패라 그때까지 바꾼 값(앞 Actor·원소,
// 같은 원소의 앞 항목)은 되돌리지 않는다: 호출자는 버릴 사본에서 부르고 실패하면 사본을 버린다),
// callback 오류, 할당 실패. 실패하면 issued의 내용은 정해지지 않는다.
ROCKS_WORLD_API Result<void> RemapEntities(ObjectRegistry& registry, TypeRegistry& types,
                                           const ObjectAccessContext& access,
                                           Span<const ObjectHandle> nodes,
                                           const EntityRemapCallbacks& callbacks,
                                           Array<EntityRemap>& issued) noexcept;

// 편입하지 않은 level(Editor 구성의 저장 노드 — 레벨 본문 사본)의 배치 원소마다 원소 타입 hook의
// reissueTexts로 원소 payload의 고른 에셋 문구 id를 owner에서 파생한 값으로 바꾼다(Docs/Design/
// Localization 7.3절 "LZ5c3e2b1 구현 규칙" — 본문 인코딩의 WorldBodyRewrite::textIds와 같은 값).
// 인스턴스 Guid·Entity ID는 바꾸지 않는다. hook은 placement(user, 타입)로 찾는다. 빈 원소는
// 건너뛰고, hook에 reissueTexts가 없는 타입은 문구를 담지 않는 타입이라 건너뛴다. 바꾼 Text 값
// 수를 돌려준다.
//
// 사용 예(레벨 재발급 hook — 임시 Registry에 올린 본문):
//   auto texts = RewriteLevelPlacementTextIds(registry, access, level, &FindHook, &table, self,
//                                             chosen);
//
// 오류: level이 Level이 아님 TypeMismatch, 편입한 Level·chosen이 비었거나 목록 꼴이 아님·owner
// null·placement null InvalidArgument, hook 없는 배치 원소 타입 NotFound(Error 로그), hook 오류
// (손상 payload CorruptData 등 — 그때까지 바꾼 값은 남는다), 객체 접근 오류.
ROCKS_WORLD_API Result<usize> RewriteLevelPlacementTextIds(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle level,
    const EntityRemapPlacementHook* (*placement)(void* user, TypeId type) noexcept, void* user,
    AssetId owner, Span<const Guid> chosen) noexcept;

// RemapEntities의 staged 판이다(Docs/Design/Prefab 15.17절 — 프리팹 펼치기가 Commit 전에 층마다
// 다시 매긴다). nodes는 transaction의 공개 전 객체(그래프 Stage·생성)이고, Actor는 트랜잭션
// GetForWrite로, SoftEntityId 값은 PathRead·PathWrite(PathTarget::Staged — ReadOnly를 막지 않고
// setter·통지가 없다)로 읽고 쓴다. 대응표·겹침 검사·deriveExpanded·cleared·clearUnmatched 규칙은
// RemapEntities와 같다. 배치 원소 hook은 받지 않는다. transaction의 소유 스레드 전용이다.
//
// 사용 예(프리팹 펼치기 — 중첩 층 노드를 그 NodeGuid로 감싼다):
//   auto remapped = RemapStagedEntities(transaction, types, layerNodes, callbacks, issued);
//
// 오류: nodes에 Level이 있음 InvalidArgument(배치 원소 다시 매기기는 게시 판만), 공개 전 객체가
// 아닌 handle(트랜잭션 Get·AcquireType 오류 — StaleHandle 등), 그 밖은 RemapEntities와 같다(바꾸기
// 단계 실패는 그때까지 바꾼 값을 남긴다 — 호출자는 트랜잭션을 버린다).
ROCKS_WORLD_API Result<void> RemapStagedEntities(ConstructionContext& transaction,
                                                 TypeRegistry& types,
                                                 Span<const ObjectHandle> nodes,
                                                 const EntityRemapCallbacks& callbacks,
                                                 Array<EntityRemap>& issued) noexcept;

} // namespace rocks
