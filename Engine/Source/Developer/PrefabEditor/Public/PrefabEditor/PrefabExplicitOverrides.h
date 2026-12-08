#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/OverrideSet.h>
#include <Object/PropertyPath.h>

// 프리팹 인스턴스의 명시 override 집합이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.8.1절 PF4e2 —
// UE 인스턴스 property의 "override로 표시" 대응). 수집(CollectPrefabOverrides)은 원형과 다른 값만
// 기록하지만, 여기 넣은 단위·key는 원형과 같아도 기록한다 — 사용자가 고친 값은 뒤에 원형이 바뀌어도
// 인스턴스 값으로 남는다(3.5절 D16). 노드는 NodeGuid로 가리키므로 다시 spawn해도 그대로 쓴다.
//
// 스레드: 소유 스레드(편집기 게임 스레드) 전용이다. 이동만 된다.
namespace rocks {

class DetachedValue;
struct ObjectAccessContext;
class ObjectRegistry;
class TypeLease;

// 명시 key 하나다(최상위 key 단위 필드 — Prefab IsPrefabKeyField).
struct PrefabExplicitKey {
    explicit PrefabExplicitKey(Allocator& allocator) noexcept : key(allocator) {
    }

    // key 단위 필드 ID다.
    Guid field;
    // key의 ValueKind다(Set 원소 종류·Map 키 종류).
    uint32 keyKind = 0;
    // key의 정규형 byte다(AppendPathKey — 저장 Record의 Map·Set 항목 key byte와 같다).
    Array<uint8> key;
};

// 노드 하나의 명시 항목이다.
struct PrefabExplicitNode {
    explicit PrefabExplicitNode(Allocator& allocator) noexcept : units(allocator), keys(allocator) {
    }

    // 명시 override 단위다(AddOverrideUnits 정규형).
    OverrideSet units;
    // 명시 key다((field, keyKind, key byte) 순 — 중복 없음).
    Array<PrefabExplicitKey> keys;
};

// 인스턴스 하나의 명시 override 집합이다.
//
// 사용 예(편집기가 원형과 같은 값을 쓴 뒤에도 그 값을 고정):
//   PrefabExplicitOverrides explicitOverrides(allocator);
//   const PathStep steps[] = {{PowerId}};
//   if (auto added = explicitOverrides.Add(nodeGuid, lease, steps); !added) { ... }
//   input.explicitOverrides = &explicitOverrides;   // 수집이 같은 값이어도 기록한다
class ROCKS_PREFABEDITOR_API PrefabExplicitOverrides {
public:
    explicit PrefabExplicitOverrides(Allocator& allocator) noexcept;
    PrefabExplicitOverrides(PrefabExplicitOverrides&&) noexcept = default;
    PrefabExplicitOverrides& operator=(PrefabExplicitOverrides&&) noexcept = default;
    PrefabExplicitOverrides(const PrefabExplicitOverrides&) = delete;
    PrefabExplicitOverrides& operator=(const PrefabExplicitOverrides&) = delete;

    // path(lease 스키마로 해석한 경로)를 override 단위로 정규화해(AddOverrideUnits — 원소·key
    // 단계는 그 필드에서 자른다) node의 명시 단위로 더한다. 단위를 모두 검사한 뒤에 더하므로
    // 실패하면 집합은 그대로다. 최상위 root의 relativeTransform·attachParent는 인스턴스마다
    // 다르므로 막지 않는다 — 수집이 앵커 있는 root의 relativeTransform은 쓰고, 나머지는 쓰지 못한
    // 명시 단위로 진단한다. 오류:
    //   InvalidArgument — node 0, 단위가 최상위 key 단위 필드(key는 AddKey로만), 최상위 필드가 소유
    //                     목록·Actor entityGuid·복제 제외(PrefabSpawnSkippedFlags)·Transient·Event
    //   NotFound·TypeMismatch — 정규화 오류(AddOverrideUnits)
    //   OutOfMemory     — 할당
    Result<void> Add(const Guid& node, const TypeLease& lease, Span<const PathStep> path) noexcept;
    // Add와 같은 정규화로 node의 명시 단위를 지운다(없으면 무동작). 오류: RemoveOverrideUnits와
    // 같다(할당 없음).
    Result<void> Remove(const Guid& node, const TypeLease& lease,
                        Span<const PathStep> path) noexcept;
    // node의 최상위 key 단위 필드 field에 명시 key를 더한다(이미 있으면 성공). 수집은 인스턴스에 그
    // key가 있으면 지금 값을 넣기·쓰기로, 없으면 지움으로 기록한다.
    // 오류: node 0·key가 정규형이 아님(ReadPathKey) InvalidArgument, field가 lease 스키마에 없음
    // NotFound, key 단위 필드가 아니거나 복제 제외 필드 InvalidArgument, key.kind가 Set 원소·Map
    // 키 종류와 다름 TypeMismatch, 할당 OutOfMemory(집합은 그대로).
    Result<void> AddKey(const Guid& node, const TypeLease& lease, const Guid& field,
                        const PathKey& key) noexcept;
    // field의 key 여럿을 한 번에 더한다(AddKey와 같은 검사 — 하나라도 거부되면 아무것도 더하지
    // 않는다). 기존 목록과 byte 순으로 한 번 병합하므로 key 수에 선형이다(큰 Map 통째 대입의 key
    // 추출). 오류: AddKey와 같다(실패하면 집합은 그대로).
    Result<void> AddKeys(const Guid& node, const TypeLease& lease, const Guid& field,
                         Span<const PathKey> keys) noexcept;
    // 명시 key 하나를 지운다(없으면 무동작). key.wire는 AddKey가 받은 정규형 byte와 같아야 찾는다
    // (정규형이 아닌 byte는 찾지 못하고 아무것도 하지 않는다).
    void RemoveKey(const Guid& node, const Guid& field, const PathKey& key) noexcept;
    // node의 명시 항목을 모두 지운다(노드를 지우거나 되돌릴 때).
    void Forget(const Guid& node) noexcept;

    // node의 명시 단위다(없으면 null). 다음 변경까지 유효하다.
    const OverrideSet* Units(const Guid& node) const noexcept;
    // node의 명시 key다(없으면 빈 span). 다음 변경까지 유효하다.
    Span<const PrefabExplicitKey> Keys(const Guid& node) const noexcept;

    bool IsEmpty() const noexcept {
        return nodes_.IsEmpty();
    }

    // 항목·key 추출의 임시 값을 만드는 allocator다.
    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

private:
    // node 항목을 찾거나 만든다.
    Result<PrefabExplicitNode*> Acquire(const Guid& node) noexcept;
    // 비면 node 항목을 지운다.
    void Trim(const Guid& node) noexcept;

    Allocator* allocator_;
    HashMap<Guid, PrefabExplicitNode> nodes_;
};

// 게시한 단위 하나(unit — 선택자 없는 경로)의 옛 값 before와 object의 지금 값을 key로 비교해 바뀐
// key를 node의 명시 key로 더한다(13.8.1절 — 대입 묶음 Publish의 PublishedAssignments::OldValue,
// 편집기 경로 쓰기는 쓰기 전에 PathDetach로 뜬 상자). unit이 한 단계이고 그 필드가 key 단위 필드일
// 때만 일하고 그 밖은 무동작 성공이다(게시 묶음의 단위를 모두 넘겨도 된다). 한쪽에만 있는 key와,
// Map이면 양쪽에 있고 값이 다른 key를 더한다 — 넣기·지우기 구분은 수집이 지금 값으로 정한다.
//
// 사용 예(텍스트 대입 묶음 게시 뒤):
//   auto published = prepared.Value().Publish();
//   for (usize index = 0; index < published.Value().UnitCount(); ++index) {
//       (void)RecordPrefabKeyChanges(explicitOverrides, nodeGuid, registry, access, object,
//                                    published.Value().UnitPath(index),
//                                    published.Value().OldValue(index));
//   }
//
// 오류: object의 타입·경로 연산 오류(AcquireType·PathReadKeys·PathRead — StaleHandle·Busy 등),
// key 변환 오류(AcquireNameFieldText·AppendPathKey), 할당 OutOfMemory(그때까지 더한 key는 남는다 —
// 명시 key가 더 있어도 수집이 지금 값을 기록할 뿐이다).
ROCKS_PREFABEDITOR_API Result<void>
RecordPrefabKeyChanges(PrefabExplicitOverrides& explicitOverrides, const Guid& node,
                       ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle object, PropertyPath unit, DetachedValue& before) noexcept;

} // namespace rocks
