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
// 인스턴스 값으로 남는다(3.5절 D16). 노드는 주소(중첩 경로 + NodeGuid — PrefabNodeRef)로 가리키므로
// 다시 spawn해도 그대로 쓰고, 같은 prefab을 두 번 중첩해도 사본마다 따로다(Docs/Design/Prefab
// 12-Pf6NestingVariant.ko.md 15.27절 PF6d3).
//
// 스레드: 소유 스레드(편집기 게임 스레드) 전용이다. 이동만 된다.
namespace rocks {

class DetachedValue;
struct ObjectAccessContext;
class ObjectRegistry;
class PrefabArchetype;
struct PrefabNodeAddress;
class TypeLease;

// 명시 override가 가리키는 노드 주소의 보기다(PrefabNodeAddress와 같은 뜻 — 원형 노드는 중첩
// 인스턴스 경로 + 그 층 NodeGuid, 본문 노드·추가 노드는 빈 경로 + NodeGuid). 호출 동안만 경로
// 배열을 본다.
//
// 사용 예:
//   explicitOverrides.Add(PrefabNodeRef(bodyNodeGuid), lease, steps);          // 본문 노드
//   const Guid path[] = {nestedInstanceGuid};
//   explicitOverrides.Add(PrefabNodeRef(path, innerNodeGuid), lease, steps);   // 중첩 노드
//   explicitOverrides.Units(address);                    // PrefabNodeAddress에서 암시 변환
struct ROCKS_PREFABEDITOR_API PrefabNodeRef {
    // 빈 경로 주소다(본문 노드·추가 노드).
    explicit PrefabNodeRef(const Guid& node) noexcept : node(node) {
    }

    PrefabNodeRef(Span<const Guid> instancePath, const Guid& node) noexcept
        : instancePath(instancePath), node(node) {
    }

    PrefabNodeRef(const PrefabNodeAddress& address) noexcept;

    Span<const Guid> instancePath;
    Guid node;
};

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

    bool IsEmpty() const noexcept {
        return units.IsEmpty() && keys.IsEmpty();
    }
};

// 노드 하나의 표지가 바뀐 차이다(DiffPrefabExplicitNodes). undo 기록이 쥔다.
struct PrefabExplicitChange {
    explicit PrefabExplicitChange(Allocator& allocator) noexcept
        : added(allocator), removed(allocator) {
    }

    bool IsEmpty() const noexcept {
        return added.IsEmpty() && removed.IsEmpty();
    }

    PrefabExplicitNode added;
    PrefabExplicitNode removed;
};

// before에서 after로 바뀐 표지를 out에 쓴다(out은 들어올 때 비운다). 오류: 할당 실패(out은 빈다).
ROCKS_PREFABEDITOR_API Result<void> DiffPrefabExplicitNodes(const PrefabExplicitNode& before,
                                                            const PrefabExplicitNode& after,
                                                            PrefabExplicitChange& out) noexcept;

// 인스턴스 하나의 명시 override 집합이다. 노드 열쇠는 주소 Entity(DerivePrefabAddressEntity —
// 빈 경로면 NodeGuid)다. 항목은 찾기만 하고 열거하지 않는다.
//
// 사용 예(편집기가 원형과 같은 값을 쓴 뒤에도 그 값을 고정):
//   PrefabExplicitOverrides explicitOverrides(allocator);
//   const PathStep steps[] = {{PowerId}};
//   if (auto added = explicitOverrides.Add(PrefabNodeRef(nodeGuid), lease, steps); !added) { ... }
//   input.explicitOverrides = &explicitOverrides;   // 수집이 같은 값이어도 기록한다
//
// 주소 검사: node 0·경로 길이 MaxPrefabNestingDepth 초과·경로 원소 0은 더하는 연산(Add·AddKey·
// AddKeys) InvalidArgument이고, 찾기·지우기(Remove·RemoveKey·Forget·Units·Keys)는 없는 항목과
// 같다.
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
    //   InvalidArgument — 주소 검사(위), 단위가 최상위 key 단위 필드(key는 AddKey로만), 최상위
    //                     필드가 소유 목록·Actor entityGuid·복제 제외(PrefabSpawnSkippedFlags)·
    //                     Transient·Event
    //   NotFound·TypeMismatch — 정규화 오류(AddOverrideUnits)
    //   OutOfMemory     — 할당
    Result<void> Add(PrefabNodeRef node, const TypeLease& lease,
                     Span<const PathStep> path) noexcept;
    // Add와 같은 정규화로 node의 명시 단위를 지운다(없으면 무동작). 오류: RemoveOverrideUnits와
    // 같다(할당 없음).
    Result<void> Remove(PrefabNodeRef node, const TypeLease& lease,
                        Span<const PathStep> path) noexcept;
    // node의 명시 단위 가운데 unit과 그 아래 단위를 지운다(없으면 무동작). unit은 이미 정규화한
    // 단위(필드 ID 사슬 — override 값 항목 경로)라 lease가 필요 없다. Apply가 원형으로 올린 값의
    // 표지를 지울 때 쓴다(Docs/Design/Prefab 16.29.12절 PF7c2c).
    //
    // 사용 예:
    //   explicitOverrides.RemoveUnder(address, value.path.View());
    void RemoveUnder(PrefabNodeRef node, Span<const Guid> unit) noexcept;
    // node의 최상위 key 단위 필드 field에 명시 key를 더한다(이미 있으면 성공). 수집은 인스턴스에 그
    // key가 있으면 지금 값을 넣기·쓰기로, 없으면 지움으로 기록한다.
    // 오류: 주소 검사(위)·key가 정규형이 아님(ReadPathKey) InvalidArgument, field가 lease 스키마에
    // 없음 NotFound, key 단위 필드가 아니거나 복제 제외 필드 InvalidArgument, key.kind가 Set
    // 원소·Map 키 종류와 다름 TypeMismatch, 할당 OutOfMemory(집합은 그대로).
    Result<void> AddKey(PrefabNodeRef node, const TypeLease& lease, const Guid& field,
                        const PathKey& key) noexcept;
    // field의 key 여럿을 한 번에 더한다(AddKey와 같은 검사 — 하나라도 거부되면 아무것도 더하지
    // 않는다). 기존 목록과 byte 순으로 한 번 병합하므로 key 수에 선형이다(큰 Map 통째 대입의 key
    // 추출). 오류: AddKey와 같다(실패하면 집합은 그대로).
    Result<void> AddKeys(PrefabNodeRef node, const TypeLease& lease, const Guid& field,
                         Span<const PathKey> keys) noexcept;
    // 명시 key 하나를 지운다(없으면 무동작). key.wire는 AddKey가 받은 정규형 byte와 같아야 찾는다
    // (정규형이 아닌 byte는 찾지 못하고 아무것도 하지 않는다).
    void RemoveKey(PrefabNodeRef node, const Guid& field, const PathKey& key) noexcept;
    // path나 그 아래에 node의 명시 항목이 있는지다. key 단위 필드면 그 필드의 명시 key도 본다.
    // 오류: AddOverrideUnits와 같다.
    Result<bool> IsMarked(PrefabNodeRef node, const TypeLease& lease,
                          Span<const PathStep> path) const noexcept;
    // path와 그 아래의 명시 항목을 모두 지운다. key 단위 필드면 그 필드의 명시 key도 지운다(없으면
    // 무동작). 오류: RemoveOverrideUnits와 같다(할당 없음).
    Result<void> Unmark(PrefabNodeRef node, const TypeLease& lease,
                        Span<const PathStep> path) noexcept;
    // node의 명시 항목을 모두 지운다(노드를 지우거나 되돌릴 때).
    void Forget(PrefabNodeRef node) noexcept;
    // node의 명시 항목을 out에 복사한다(없으면 out을 비운다). 편집 전후를 견줄 때 쓴다. 오류: 할당
    // 실패(out은 빈다).
    Result<void> CopyNode(PrefabNodeRef node, PrefabExplicitNode& out) const noexcept;
    // node의 명시 항목에서 remove를 빼고 add를 더한다. 이미 없는 것을 빼거나 이미 있는 것을 더하는
    // 것은 무동작이다. 항목은 이 집합에서 얻은 것이어야 한다(CopyNode, DiffPrefabExplicitNodes.
    // 스키마로 다시 검사하지 않는다). 실패하면 집합은 그대로다. 오류: 주소 검사(위)
    // InvalidArgument, 할당 실패.
    //
    // 사용 예(한 편집의 표지를 되돌린다):
    //   PrefabExplicitChange change(allocator);
    //   if (auto made = DiffPrefabExplicitNodes(before, after, change); !made) { ... }
    //   (void)explicitOverrides.ChangeNode(address, change.removed, change.added);
    Result<void> ChangeNode(PrefabNodeRef node, const PrefabExplicitNode& add,
                            const PrefabExplicitNode& remove) noexcept;
    // archetype의 주소 별칭(PrefabArchetype::Aliases)을 따라 옛 주소 표지를 대상 정규 주소로
    // 옮긴다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 명시 표지 — 노드 열쇠가 주소
    // Entity라 선언 subobject의 옛 주소와 정규 주소의 열쇠가 다르다). 두 열쇠가 같으면 건너뛰고,
    // 대상 열쇠에 이미 표지가 있으면 단위·key를 합친다. 표지는 편집기가 인스턴스마다 쥐므로(엔진
    // 전파는 표지를 받지 않는다) 표지를 쥔 쪽이 전파(PrefabRebaseResult::rebased) 뒤 새 원형으로
    // 부른다. 별칭이 없거나 이미 옮겼으면 아무것도 하지 않으므로 여러 번 불러도 된다. 별칭 하나씩
    // 옮기며, 할당 실패면 그 별칭 앞까지 옮긴 채 OutOfMemory다(그 별칭의 표지는 그대로). 접두
    // 별칭(PrefabArchetype::PathAliases — Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.12절)도
    // 따른다: 경로 행마다(노드는 행을 공유한다), 그리고 노드 별칭 from마다 그 경로로 풀리는 옛
    // 경로를 모두 넓혀(VisitPrefabAliasSources) 그 옛 열쇠의 표지를 옮긴다. 넓힌 옛 주소는 정방향
    // 해석(FindNode)이 같은 노드로 풀 때만 옮긴다(정상 노드가 가리거나 더 긴 별칭이 먼저 맞으면
    // 그 주소는 다른 노드의 주소다 — 16.33.13절).
    //
    // 사용 예:
    //   if (auto moved = explicitOverrides.ApplyAliases(*record->archetype); !moved) { ... }
    Result<void> ApplyAliases(const PrefabArchetype& archetype) noexcept;

    // node의 명시 단위다(없으면 null). 다음 변경까지 유효하다.
    const OverrideSet* Units(PrefabNodeRef node) const noexcept;
    // node의 명시 key다(없으면 빈 span). 다음 변경까지 유효하다.
    Span<const PrefabExplicitKey> Keys(PrefabNodeRef node) const noexcept;

    bool IsEmpty() const noexcept {
        return nodes_.IsEmpty();
    }

    // 항목·key 추출의 임시 값을 만드는 allocator다.
    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

private:
    // node 주소의 내부 열쇠(주소 Entity)다. 주소 검사에 걸리면 false다.
    static bool KeyOf(PrefabNodeRef node, Guid& key) noexcept;
    // node 항목을 찾거나 만든다.
    Result<PrefabExplicitNode*> Acquire(const Guid& node) noexcept;
    // 비면 node 항목을 지운다.
    void Trim(const Guid& node) noexcept;
    // from 항목을 to 항목으로 옮긴다(to가 있으면 합친다 — 실패하면 둘 다 그대로).
    Result<void> MoveEntry(const Guid& from, const Guid& to) noexcept;
    // from 열쇠에 표지가 있고 to와 다르면 옮긴다.
    Result<void> MoveIfMarked(const Guid& from, const Guid& to) noexcept;
    // 옛 경로 oldPath의 (oldPath, node NodeGuid) 열쇠에 표지가 있고 archetype이 그 주소를 node로
    // 풀면(정상 노드가 가리거나 더 긴 별칭이 먼저 맞으면 다른 노드다) node 열쇠로 옮긴다.
    Result<void> MoveIfResolves(const PrefabArchetype& archetype, Span<const Guid> oldPath,
                                uint32 node) noexcept;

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
// key 변환 오류(AcquireNameFieldText·AppendPathKey), node 주소 검사 InvalidArgument(AddKeys), 할당
// OutOfMemory(그때까지 더한 key는 남는다 — 명시 key가 더 있어도 수집이 지금 값을 기록할 뿐이다).
ROCKS_PREFABEDITOR_API Result<void>
RecordPrefabKeyChanges(PrefabExplicitOverrides& explicitOverrides, PrefabNodeRef node,
                       ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle object, PropertyPath unit, DetachedValue& before) noexcept;

} // namespace rocks
