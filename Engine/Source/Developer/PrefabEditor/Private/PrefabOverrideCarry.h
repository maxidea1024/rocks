#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/TypeLease.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <PrefabEditor/PrefabOverrideCollect.h>

// 수집의 옮기기 부품이다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.6절·16.15절 PF7a1b): spawn이
// 적용하지 못한 고아·검토 항목을 옛 주소째 다음 집합으로 옮긴다. 수집(PrefabOverrideCollect.cpp)만
// 쓴다.
namespace rocks {

class TypeRegistry;

namespace prefab_editor_detail {

// 합치기가 읽는 평소 수집 결과의 노드 정보다.
struct PrefabCarryNodes {
    // 지금 원형 노드마다 원형 노드 타입이다(길이 = 지금 원형 노드 수).
    Span<const TypeLease> archetypeTypes{};
    // 지금 원형 노드마다 인스턴스에 살아 있는지(1)다.
    Span<const uint8> alive{};
    // 지금 원형 노드마다 스크립트 재생성이 잃었는지(1)다(그 노드의 옮긴 항목은 버리지 않는다 —
    // Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.79절 c6b-D4).
    Span<const uint8> lost{};
    // 평소 추가 노드마다 타입이다(주소 순 — NestedInstance는 빈 lease).
    Span<const TypeLease> addedTypes{};
};

// 수집 한 번의 옮기기 상태다. Prepare → (평소 수집) → Merge 순서로 한 번씩 부른다.
class PrefabCarry {
public:
    PrefabCarry(Allocator& allocator, TypeRegistry& types, const PrefabArchetype& archetype,
                const PrefabCollectCarried& carried, const Guid& instanceGuid) noexcept;

    // 옮길 항목을 고르고 지금 원형에 없는 옛 원형 주소(옮길 값·key 주소, 옮길 추가 노드 부모, 옮길
    // 값·추가 노드 payload의 U32 번호가 가리킬 수 있는 주소)를 out.addresses 끝에 넣는다. 지금 원형
    // 노드 주소를 모두 넣은 뒤, archetypeNodes를 정하기 전에 부른다(뒤에 매기는 추가 노드 번호가 그
    // 뒤로 밀린다). 오류: carried 위반 InvalidArgument(Error 로그), 옛 집합 검증 실패(그대로), 할당
    // 실패 OutOfMemory.
    Result<void> Prepare(PrefabOverrideSet& out) noexcept;

    // 평소 결과 out(정렬·편집 범위 검사 뒤)에 옮긴 항목을 더한다. 옮긴 추가 노드는 추가 부분 끝,
    // 옮긴 값·key와 타입 행은 끝에 붙인다 — 호출자가 다시 정렬한다. issues는 진단을 끝에 붙인다.
    // 오류: 할당 실패 OutOfMemory, 타입 조회 오류(그대로).
    Result<void> Merge(PrefabOverrideSet& out, const PrefabCarryNodes& nodes,
                       Array<PrefabOverrideIssue>& issues) noexcept;

private:
    // 옛 집합 번호 하나의 새 번호다(0 = 없음).
    uint32 MapNumber(uint32 old) const noexcept;
    // 옛 주소 번호의 NodeGuid다.
    Guid OldNode(uint32 old) const noexcept;
    // 옛 원형 주소의 지금 원형 노드 번호를 찾는다(없으면 0).
    Result<uint32> FindArchetypeNode(const PrefabNodeAddress& address) const noexcept;
    // 옛 원형 주소가 빼는 층(carried.removedLayers) 안인지다(경로 머리가 그 G).
    bool UnderRemovedLayer(const PrefabNodeAddress& address) const noexcept;
    // 옛 추가 노드 번호를 정하고(부모가 사라진 것은 버린다) 표가 항등인지 돌려준다.
    bool NumberAddedNodes(uint32 firstNumber) noexcept;
    // 옮긴 추가 노드 Record를 다시 쓴다. 버린 것이 있으면 참이다.
    Result<bool> RewriteAddedRecords(Array<PrefabOverrideIssue>& issues) noexcept;
    // 새 주소 address(옛 주소 old)의 항목이 쓰는 타입 후보(candidates_)와 단위 스키마(lease —
    // 없으면 null, scratch에 빌릴 수 있다)를 정한다.
    Result<void> ResolveTypes(uint32 old, uint32 address, Span<const Guid> path,
                              const PrefabOverrideSet& out, const PrefabCarryNodes& nodes,
                              TypeLease& scratch, const TypeLease*& lease) noexcept;
    // 진단을 붙인다(path는 새 주소로 정한다).
    Result<void> AddIssue(Array<PrefabOverrideIssue>& issues, AssetDiagnosticCode code,
                          PrefabOverrideEntryKind kind, uint32 entry, uint32 old,
                          uint32 address) const noexcept;
    // 스키마로 다시 쓸 수 없는 payload(wire 값 하나)를 wire만으로 본다(16.17절): 번호 표가 바꾸는
    // 번호일 수 있는 U32 자리도, 걸을 수 없는 자리도 없으면 byte 그대로 옮겨도 된다(null). 아니면
    // 버리는 까닭이다. 오류: 할당 실패 OutOfMemory(그 밖의 걷기 오류는 까닭이 된다).
    Result<const char*> CheckBytes(uint32 wire, Span<const uint8> payload) noexcept;

    static Result<uint32> Renumber(uint32 wire, void* user) noexcept;
    // CheckBytes의 걷기 콜백이다(바뀔 수 있는 번호를 센다).
    static Result<void> NoteNumber(uint32 value, void* user) noexcept;

    Allocator& allocator_;
    TypeRegistry& types_;
    const PrefabArchetype& archetype_;
    const PrefabCollectCarried& carried_;
    Guid instanceGuid_;
    // 옮기기가 있는지다(항목이 있음).
    bool active_ = false;
    // 옛 값·key·추가 항목마다 옮기는지(1)다.
    Array<uint8> values_;
    Array<uint8> keys_;
    Array<uint8> added_;
    // 옛 원형 주소마다 새 번호다(0 = 없음).
    Array<uint32> archetypeMap_;
    // 옛 추가 주소마다 새 번호다(0 = 없음).
    Array<uint32> addedMap_;
    // 옮길 추가 노드마다 버렸는지(1)와 새 부모 번호다.
    Array<uint8> addedDropped_;
    Array<uint32> addedParents_;
    // 옮길 추가 노드마다 다시 쓴 Record다(표가 항등이면 비고 원본을 쓴다).
    Array<Array<uint8>> addedRecords_;
    // 옮길 추가 노드마다 null로 바꾼 참조가 있었는지(1)다.
    Array<uint8> addedCleared_;
    // 지금 항목의 타입 후보다(ResolveTypes).
    Array<Guid> candidates_;
    // 지금 원형 노드 수(옮긴 원형 주소의 앞)다.
    uint32 currentArchetypeNodes_ = 0;
    // 평소 추가 노드 수다(Merge가 정한다).
    uint32 normalAdded_ = 0;
    // 번호 표가 항등인지다.
    bool identity_ = true;
    // 다시 쓰기 콜백이 null로 바꾼 참조 수다.
    usize cleared_ = 0;
    // CheckBytes가 찾은, 번호 표가 바꾸는 번호 수다.
    usize ambiguous_ = 0;
    // 원형 정규 주소로 바꾼 옛 집합과 그것을 가리키는 포인터다(Prepare가 정한다).
    PrefabOverrideSet canonical_;
    const PrefabOverrideSet* set_ = nullptr;
};

} // namespace prefab_editor_detail

} // namespace rocks
