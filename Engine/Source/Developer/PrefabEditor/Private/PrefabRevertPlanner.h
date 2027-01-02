#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Guid.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/ObjectAccessContext.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabArchetype.h>

// 원형 값으로 되돌리는 계획·쓰기 부품이다. PF4f 되돌리기(Docs/Design/Prefab/10-Pf4Override.ko.md
// 13.8.2절)와 PF7b 제자리 갱신(16-Pf7bInPlace.ko.md 16.24.3절)이 같이 쓴다: 원형 NodeTable·노드
// 판정 → 단위마다 거부 검사·PlanRevertTo 계획(참조 → 인스턴스 handle, SoftEntityId → 이 인스턴스
// 파생 ID) → 모두 계획한 뒤 쓰기.
//
// 스레드: 편집기 게임 스레드(World 소유 스레드) 전용이다. 부르는 쪽이 World 접근 scope를 연다.
namespace rocks {

class World;

namespace prefab_editor_detail {

// 단위를 되돌릴 수 없는 까닭이다(CheckUnit·PlanUnit 실패의 분류 — 되돌리기는 Error 로그, 제자리
// 갱신은 다시 spawn 까닭).
enum class PrefabRevertRejection : uint8 {
    None,
    // spawn이 정하는 필드이거나 override 단위가 아닌 필드다(소유 목록·Actor entityGuid·복제 제외·
    // Transient·Event) — InvalidArgument.
    SpawnField,
    // 최상위 root의 attachParent, 앵커 없는 최상위 root의 relativeTransform이다(14.6절) —
    // Unsupported.
    TopRoot,
    // 구조 필드(setter 없는 ReadOnly)·재생하지 못하는 값이다(PlanRevertTo Unsupported) —
    // Unsupported.
    Unplannable
};

class PrefabRevertPlanner {
public:
    // archetype은 되돌릴 값의 원형이다. nodes는 원형 노드 순서의 인스턴스 handle이고(archetype 노드
    // 수와 같은지는 부르는 쪽이 본다), instanceGuid·entityFrame은 SoftEntityId 파생 ID의 인스턴스와
    // 파생 틀이다(틀은 비면 [instanceGuid] — Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md O2). 모두 이
    // 부품보다 오래 산다.
    PrefabRevertPlanner(Allocator& allocator, World& world, const PrefabArchetype& archetype,
                        const Guid& instanceGuid, Span<const Guid> entityFrame,
                        Span<const ObjectHandle> nodes) noexcept;

    PrefabRevertPlanner(const PrefabRevertPlanner&) = delete;
    PrefabRevertPlanner& operator=(const PrefabRevertPlanner&) = delete;

    // 원형 NodeTable을 읽고 노드 타입·생존을 판정한다(수집과 같은 판정 — PrefabNodeJudge). 오류:
    // 본문 읽기 오류, 판정 오류(다른 Registry WrongContext·타입이 다르거나 옮긴 노드
    // InvalidArgument), 할당 실패.
    Result<void> Begin() noexcept;

    usize NodeCount() const noexcept {
        return table_.Size();
    }

    // 인스턴스 노드 node가 살아 있는지다(Begin 뒤).
    bool Alive(usize node) const noexcept {
        return alive_[node] != 0;
    }

    // 원형 노드 node의 타입이다(Begin 뒤 — 살아 있는 노드는 인스턴스 노드 타입과 같다).
    const TypeLease& NodeType(usize node) const noexcept {
        return expected_[node];
    }

    // 원형 본문 NodeTable 항목이다(Begin 뒤 — record는 원형 본문 안).
    const GraphNodeTableEntry& Entry(usize node) const noexcept {
        return table_[node];
    }

    // 원형 노드 node의 기준 Record다(그래프 저장과 같은 고르기 — AcquireNodeBaseline). 오류:
    // AcquireNodeBaseline의 오류.
    Result<NodeBaseline> Baseline(usize node) noexcept;

    // 원형 노드 node의 단위 path 원형 값이다(본문 Record → 노드 기준 Record — 둘 다 없으면 found
    // 거짓). 오류: Record 찾기·기준 Record 오류.
    Result<void> ArchetypeUnit(usize node, Span<const Guid> path, RecordUnit& unit,
                               bool& found) noexcept;

    // 노드 node의 최상위 필드 field 단위를 되돌릴 수 있는지 본다(쓰기 전 거부 검사). 거부면
    // rejection에 까닭을 두고 그 오류다(SpawnField InvalidArgument, TopRoot Unsupported). 로그는
    // 부르는 쪽 몫이다. 그 밖의 오류: 원형 부착 읽기 오류.
    Result<void> CheckUnit(usize node, const FieldSchema& field,
                           PrefabRevertRejection& rejection) noexcept;

    // 노드 node의 단위 chain(필드 ID 사슬)을 원형 값으로 되돌리는 계획을 더한다. keys가 하나면 끝
    // 단계가 그 key다(key 단위 필드 — 원형에 있으면 넣기·쓰기, 없으면 지우기). 같은 노드의 같은
    // 최상위 필드 계획은 하나로 잇는다(setter 한 번). PlanRevertTo가 Unsupported면 rejection
    // Unplannable이다(로그는 부르는 쪽). 오류: 원형에 단위가 없음 CorruptData(Error 로그), 단계 수
    // 초과 InvalidArgument, PlanRevertTo·참조 풀기의 오류, 할당 실패.
    Result<void> PlanUnit(usize node, Span<const Guid> chain, Span<const PathKey> keys,
                          PrefabRevertRejection& rejection) noexcept;

    // 세운 계획을 모두 버린다.
    void ClearPlans() noexcept;

    // 계획을 쓰면 값이 바뀌는지다. 저장 형식으로 견줘야 하는 연산(컨테이너 통째 값, key)이 있으면
    // comparable을 거짓으로 둔다. 그때 결과는 뜻이 없다.
    bool WouldChange(bool& comparable) const noexcept;

    // 노드 node의 단위 unit 원형 값을 이 인스턴스의 값으로 바꿔 payload에 쓴다(SoftEntityId는
    // 파생 ID다. 참조는 원형 노드 번호 그대로다). 단위가 없으면 found가 거짓이다. 오류:
    // ArchetypeUnit의 오류, 손상된 값 CorruptData, 할당 실패.
    Result<void> InstanceUnit(usize node, Span<const Guid> unit, uint32& wire,
                              Array<uint8>& payload, bool& found) noexcept;

    usize PlanCount() const noexcept {
        return plans_.Size();
    }

    // 계획 plan의 노드와 최상위 필드다(로그용).
    usize PlanNode(usize plan) const noexcept {
        return planNodes_[plan];
    }

    Guid PlanField(usize plan) const noexcept;

    // 계획을 순서대로 쓴다(최상위 필드마다 ApplyRevert — setter 필드·컨테이너 재생은 그 필드째
    // 원자, 필드 사이는 원자가 아니다). applied는 끝낸 계획 수다(실패하면 실패한 계획 번호). 오류:
    // ApplyRevert의 오류(원형 값의 쓰기 검증 CapacityExceeded·InvalidArgument 포함), 할당 실패.
    Result<void> Apply(usize& applied) noexcept;

private:
    // node가 최상위 root(원형 Actor의 원형 rootComponent이고 원형 attachParent가 null)인지다.
    Result<bool> IsTopRoot(usize node) noexcept;
    // 원형 값의 SoftEntityId(원형 frame 주소 Entity) 하나를 이 인스턴스의 파생 ID로 바꾼다(지운
    // Actor는 빈 값 — spawn 다시 매기기와 같다, 원형에 없거나 Actor 아닌 노드의 값은 그대로).
    // user는 이 계획기다.
    static Result<Guid> RemapEntity(Guid entity, void* user) noexcept;
    // 계획의 SoftEntityId 값을 모두 바꾼다(컨테이너 통째 연산은 payload 안까지).
    Result<void> RemapEntities(RevertPlan& plan) noexcept;
    // plan을 plans_에 넣는다: 앞 계획과 노드·최상위 필드가 같으면 그 계획에 연산을 잇는다(비Atomic
    // struct 단위들이 setter를 한 번 부르고 중간 상태를 거치지 않게 — 단위 정렬이라 같은 필드는
    // 붙어 있다).
    Result<void> AddPlan(usize node, RevertPlan&& plan) noexcept;

    static Result<ObjectHandle> ResolveNode(void* user, uint32 local) noexcept;

    Allocator& allocator_;
    World& world_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    const PrefabArchetype& archetype_;
    Guid instanceGuid_;
    Span<const Guid> entityFrame_;
    Span<const ObjectHandle> nodes_;
    Array<GraphNodeTableEntry> table_;
    // 원형 번호로 옮긴 record 사본이다(여러 그래프일 때 table_ record가 가리킨다 — Docs/Design/
    // Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E8).
    Array<uint8> records_;
    Array<TypeLease> expected_;
    // 원형 노드마다 인스턴스 노드가 살아 있는지다(수집과 같은 판정 — PrefabNodeJudge).
    Array<uint8> alive_;
    Array<RevertPlan> plans_;
    // plans_ 원소마다 원형 노드 번호다.
    Array<usize> planNodes_;
    // 원형 주소 Entity → 노드 위치다(SoftEntityId 값이 있을 때만 만든다).
    HashMap<Guid, usize> nodeIndex_;
    // 마지막으로 판정한 최상위 root 노드와 그 판정이다.
    usize topRootNode_;
    bool topRoot_ = false;
    Guid entityGuidField_;
    Guid rootComponentField_;
    Guid relativeTransformField_;
    Guid attachParentField_;
    Guid softEntityField_;
};

} // namespace prefab_editor_detail

} // namespace rocks
