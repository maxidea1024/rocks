#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabOverride.h>

// override 집합 참조 번호 다시 쓰기 공용 부품이다(Docs/Design/Prefab/17-Pf7cApply.ko.md 16.29.9절,
// 18-Pf7c1Plan.ko.md 16.29.11절 — 병합과 Apply 층 나누기가 같이 쓴다): 원형 노드 타입 표, 추가 노드
// 타입, 값 payload·추가 record의 번호 다시 쓰기(스키마로 믿을 수 없으면 wire 훑기).
namespace rocks::prefab_editor_detail {

// 원형 본문 NodeTable과 노드마다 타입 lease다(선언 subobject는 소유 노드 타입의 subobject 표).
class PrefabNodeTypeTable {
public:
    explicit PrefabNodeTypeTable(Allocator& allocator) noexcept
        : allocator_(allocator), table_(allocator), types_(allocator) {
    }

    // archetype 본문 NodeTable을 읽고 노드마다 타입을 얻는다(앞 값은 버린다). 오류: NodeTable 읽기
    // 오류, 타입 lease 오류(Error 로그). 해석된 원형과 맞지 않는 NodeTable은 계약 위반(Fatal)이다.
    Result<void> Read(TypeRegistry& types, const PrefabArchetype& archetype) noexcept;

    Span<const GraphNodeTableEntry> Table() const noexcept {
        return table_.View();
    }

    // node(0부터)의 타입이다.
    const TypeLease& Type(usize node) const noexcept {
        return types_[node];
    }

    usize Size() const noexcept {
        return table_.Size();
    }

private:
    Allocator& allocator_;
    Array<GraphNodeTableEntry> table_;
    Array<TypeLease> types_;
};

// 추가 노드의 타입이다(owner는 DeclaredSubobject 소유 노드 타입 — 없으면 null). NestedInstance·
// 모르는 소유 타입·등록되지 않은 타입은 빈 lease다(참조를 담는 값이 없다 — 있으면 wire로 본다).
// 오류: 그 밖의 lease 오류.
Result<TypeLease> AcquirePrefabAddedNodeType(TypeRegistry& types, const PrefabAddedNode& node,
                                             const TypeLease* owner) noexcept;

// rows(TypeId 순)에서 type 행이다(없으면 null).
const PrefabTypeVersion* FindPrefabTypeVersion(Span<const PrefabTypeVersion> rows,
                                               const Guid& type) noexcept;

// 값 payload의 참조 번호를 map(map[번호 − 1]이 새 번호 — 0은 null)으로 다시 쓴다. lease가
// null이거나 versions에 그 타입 행이 없거나 버전이 다르거나 스키마로 걸을 수 없는 멤버가 있으면
// 원본 byte를 두고 wire로 훑는다. 결과: 참이면 다시 썼거나 바뀔 번호가 없다, 거짓이면 믿을 수 없는
// 자리에 바뀔 번호(또는 Opaque 자리)가 있다(호출자가 PrefabOverrideNeedsReview로 실패시킨다). 오류:
// 범위 밖 번호 CorruptData는 거짓으로 접는다, 할당 실패.
Result<bool> RenumberPrefabValueReferences(Allocator& allocator, TypeRegistry& types,
                                           PrefabValueOverride& value, const TypeLease* lease,
                                           Span<const PrefabTypeVersion> versions,
                                           Span<const uint32> map) noexcept;

// 추가 record의 참조 번호를 map으로 다시 쓴다(original은 record의 원본 byte — 믿을 수 없으면 되돌려
// wire로 훑는다). 결과·오류는 RenumberPrefabValueReferences와 같다. 빈 record(NestedInstance)는
// 참이다.
Result<bool> RenumberPrefabRecordReferences(Allocator& allocator, TypeRegistry& types,
                                            Array<uint8>& record, Span<const uint8> original,
                                            Span<const uint32> map) noexcept;

} // namespace rocks::prefab_editor_detail
