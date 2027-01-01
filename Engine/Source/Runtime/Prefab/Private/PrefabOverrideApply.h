#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Text/String.h>
#include <Object/ConstructionContext.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabGraphStage.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabSpawn.h>
#include <WorldBody/WorldBody.h>

// override를 담은 spawn의 적용 단계다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.6절 PF4d — spawn
// 내부). PrefabSpawn.cpp가 Stage의 afterApply로 걸고, 펼치기(Docs/Design/Prefab 15.16절)는 층
// 묶음 plan과 ApplyStaged로 부른다. registry 소유 스레드 전용이다(spawn은 Game 스레드, 펼치기는
// 임시 Registry를 만든 스레드).
namespace rocks::prefab_override_apply {

// 지금 원형에 없는 원형 노드 주소의 표지다(사라진 노드).
inline constexpr uint32 MissingNode = NumericLimits<uint32>::Max();

// 층 원형(Docs/Design/Prefab 15.29.15절)에 이미 펼쳐 둔 NestedInstance 추가 노드의 층 표지다
// (AddedNodePlan::layer — 그 층 노드는 주 층 원형 노드다, 객체를 만들지 않는다).
inline constexpr uint32 InlineLayer = MissingNode - 1;

// 추가 노드 하나의 대응이다(13.6.3절). lease가 비었으면 모르는 타입(Object)·없는 SubobjectGuid
// (DeclaredSubobject)다 — 적용 때 고아다.
struct AddedNodePlan {
    TypeLease lease;
    // DeclaredSubobject의 소유 타입 선언 subobject 표 위치다(Object는 MissingNode).
    uint32 subobjectIndex = NumericLimits<uint32>::Max();
    // lease가 있다(아는 타입·찾은 SubobjectGuid).
    bool known = false;
    // Object 타입이 Actor다(추가 루트·Component 판정).
    bool actor = false;
    // NestedInstance 추가 노드가 붙인 층 번호다(OverridePlanLayer 번호, 주 층 원형이 층 원형이면
    // InlineLayer — 그 밖은 MissingNode). 그 노드는 객체를 만들지 않는다(그 층이 노드다 —
    // Docs/Design/Prefab 15.16절).
    uint32 layer = NumericLimits<uint32>::Max();
    // Cooked에서 걷어 낸 노드다(EditorOnly 타입이거나 부모를 걷어 냄 — 13.6.4절). 만들지 않고
    // 진단도 없으며 루트가 아니다.
    bool stripped = false;
    // 검토 노드다(Record 버전이 지금 타입 버전과 다름, 또는 그 선언 subobject 노드가 그렇다 —
    // P4-D4, 13.6.3절). 만들지 않는다.
    bool reviewed = false;
    // 선언 subobject 노드 Record의 header 형이 지금 표 형과 다르다(소유 클래스의 SubobjectClass
    // 교체가 바뀌었다 — Docs/Design/Prefab 16.40.5절 개정 174). 검토 노드이고 옮김도 그 Record를
    // 올리지 않는다(그 형의 migrate가 아니다).
    bool retyped = false;
    // 흡수 후보 실효 노드 번호다(Docs/Design/Prefab/17-Pf7cApply.ko.md 16.28.7·16.29절 — Apply로
    // 원형에 들어간 추가 노드). 같은 NodeGuid의 원형 노드가 부모와 같은 층·경로에 있고(최상위
    // 추가 Actor는 주 층 빈 경로 루트, 선언 subobject는 흡수한 소유 노드의 그 SubobjectGuid 노드)
    // 노드 종류가 맞으면 그 번호, 아니면 MissingNode다. 적용이 타입을 대조해 맞으면 객체를 만들지
    // 않고 그 노드에 Record를 적용한다.
    uint32 absorb = NumericLimits<uint32>::Max();
    // 흡수 후보의 주소 Entity가 추가 노드 Entity(NodeGuid)와 같다(주 층 빈 경로 — 16.29.8절).
    // 다르면(중첩 경로·층) 흡수해도 옛 Entity 참조가 그 노드로 풀리지 않는다.
    bool absorbKeepsEntity = false;
};

// 원형 선언 subobject 노드의 대신 행이다(Docs/Design/Prefab 16.40.5절 개정 174). 지금 표 형에
// typeVersions 행이 없을 때 그 노드의 항목을 기록한 형으로 보는 행 번호(set.typeVersions 위치)와
// 그 행 형의 지금 스키마 버전이다. 없으면 row가 MissingNode다.
struct RetypedRow {
    uint32 row = NumericLimits<uint32>::Max();
    uint32 version = 0;
};

// 원형 노드 하나의 형이다(Docs/Design/Prefab 16.36절 M1a·16.40.5절). type은 지금 형(선언
// subobject는 소유 노드 타입의 subobject 표 형), field는 선언 subobject면 소유 필드 선언 형
// T(ObjectRef<T>의 T — 객체 노드는 빈 TypeId)다. 모르면(소유 타입 미등록·표에 없음) 둘 다 빈
// TypeId다.
struct ArchetypeNodeTypes {
    TypeId type{};
    TypeId field{};
};

// 원형 노드 node(층 안 번호)의 형이다. 선언 subobject는 소유 노드 형을 먼저 풀고 그 타입의
// subobject 표와 필드에서 찾는다. depth는 소유 사슬 상한이다(잘못된 표의 순환을 끊는다 — 보통
// archetype.NodeCount()). 오류: 타입 조회의 NotFound 밖 오류.
Result<ArchetypeNodeTypes> ResolveArchetypeNodeTypes(TypeRegistry& types,
                                                     const PrefabArchetype& archetype, uint32 node,
                                                     uint32 depth) noexcept;

// 층 묶음의 층 하나다(Docs/Design/Prefab 15.16절): 0번은 주 층(attach 빈 Guid), 그 뒤는 집합의
// NestedInstance 추가 노드마다 그 펼친 원형(attach = 그 추가 노드 NodeGuid G)이다.
struct OverridePlanLayer {
    const PrefabArchetype* archetype = nullptr;
    Guid attach;
};

// 집합 하나의 원형 대응이다(묶음 안 같은 집합 포인터는 대응 하나를 나눈다). 실효 노드 번호는
// 층 순서대로 층 원형 노드(Stage Nodes() 순서) 다음 추가 노드(주소 순)다(13.6.3절·15.16절 — 층이
// 하나면 원형 노드 다음 추가 노드).
struct OverridePlan {
    explicit OverridePlan(Allocator& allocator) noexcept
        : nodes(allocator), collided(allocator), skip(allocator), roots(allocator),
          rootGuids(allocator), added(allocator), layerStarts(allocator), retyped(allocator) {
    }

    const PrefabOverrideSet* set = nullptr;
    // 층 원형 노드 수의 합(실효 노드 번호에서 추가 노드가 시작하는 곳)이다.
    uint32 archetypeCount = 0;
    // 원형 노드 주소 k(1..archetypeNodes)마다 실효 노드 번호다(없으면 MissingNode).
    Array<uint32> nodes;
    // 원형 노드 주소 k마다 앞 주소와 같은 노드로 풀렸는지다(주소 별칭 — Docs/Design/Prefab/
    // 23-Pf7eUnpack.ko.md 16.32.6절, 겹친 뒤 주소는 nodes가 MissingNode, 겹침이 없으면 비었다).
    Array<uint8> collided;

    // 원형 노드 주소 address(1부터)가 겹친 뒤 주소인지다.
    bool Collided(uint32 address) const noexcept {
        return address >= 1 && address <= collided.Size() && collided[address - 1] != 0;
    }
    // 삭제 표지다(층 원형 노드 수 합 byte — 층 l의 WorldBodyLoadOptions::skipNodes는
    // [layerStarts[l], 다음 층 시작) 조각, 삭제가 없으면 비었다).
    Array<uint8> skip;
    // 실효 루트의 실효 노드 번호다(층마다 그 원형 Roots() 순서에서 삭제한 루트를 뺀 것, 그다음
    // 추가 루트 주소 순 — 13.6.2·13.6.3절)와 그 주소 Entity다(Entity ID 파생 — 주 층은 원형
    // NodeEntity, 추가 중첩 층은 DerivePrefabEntityId(G, 층 원형 NodeEntity), 추가 루트는
    // NodeGuid).
    Array<uint32> roots;
    Array<Guid> rootGuids;
    // set.added와 같은 순서의 추가 노드 대응이다.
    Array<AddedNodePlan> added;
    // 층마다 실효 노드 시작 번호다(층 수 — 0번은 0).
    Array<uint32> layerStarts;
    // 원형 노드 주소 k(1..archetypeNodes)마다 대신 행이다(Docs/Design/Prefab 16.40.5절 개정 174 —
    // 항목이 있는 원형 선언 subobject 노드의 지금 표 형에 행이 없고, 소유 필드 선언 형 T의 파생인
    // 등록 행 후보가 하나일 때만 채운다). 그런 주소가 없으면 비었다.
    Array<RetypedRow> retyped;

    // 원형 노드 주소 address(1부터)의 대신 행이다(없으면 row가 MissingNode).
    RetypedRow Retyped(uint32 address) const noexcept {
        return address >= 1 && address <= retyped.Size() ? retyped[address - 1] : RetypedRow{};
    }

    // 층 layer의 원형 노드 수다.
    uint32 LayerCount(uint32 layer) const noexcept {
        return (layer + 1 < layerStarts.Size() ? layerStarts[layer + 1] : archetypeCount) -
               layerStarts[layer];
    }
};

// set(검증한 집합)의 원형 노드 주소를 archetype 노드 번호로 풀고 삭제 표지·추가 노드 타입·실효
// 루트를 만든다(13.6절 1·13.6.2·13.6.3절). types는 추가 노드 타입을 연다. cooked면 EditorOnly 타입
// 추가 노드와 그 자손을 걷어 낸다(13.6.4절). 오류: 선언 subobject 노드
// 삭제·실효 루트 0개 InvalidArgument(rejection = PrefabRemoveNotAllowed), 추가 노드 모양 위반(부모
// 0인 Actor 아닌 타입·이름 있는 루트·부모 있는 Actor·이름 없는 Component·클래스가 아닌 타입 ID)
// InvalidArgument(rejection = PrefabOverridePathInvalid) — 모두 로그를 남긴다, 타입 조회의 그 밖의
// 오류, 할당 실패.
ROCKS_PREFAB_API Result<void> BuildOverridePlan(const PrefabArchetype& archetype,
                                                TypeRegistry& types, const PrefabOverrideSet& set,
                                                bool cooked, OverridePlan& out,
                                                AssetDiagnosticCode& rejection) noexcept;

// 층 묶음판이다(Docs/Design/Prefab 15.16절 — 위 판은 층 하나로 감싼다). 원형 노드 주소는 경로 첫
// 원소가 층 l(l ≥ 1)의 attach면 그 층에서 첫 원소를 뗀 주소로, 아니면 주 층에서 주소 그대로 푼다.
// NestedInstance 추가 노드는 attach가 그 NodeGuid인 층에 묶이고(AddedNodePlan::layer — 객체를
// 만들지 않는다) 층이 없으면 위 판처럼 Unsupported다. 단 주 층 원형이 층 원형(LayeredNested()
// 비지 않음 — 15.29.15절)이면 그 표의 G인 NestedInstance 추가 노드는 InlineLayer이고(층 노드는 주
// 층 원형 노드 [G, ...]다), 그 G는 경로 머리 모호성 검사에서 뺀다(빈 경로 NodeGuid 검사는 한다).
// 위 판의 오류에 더해: 층 모양 위반(층 0개·
// 주 층 원형 null·주 층 attach 있음·층 원형 null·attach 빔·attach가 NestedInstance 추가 노드가
// 아님·두 층이 같은 attach·층을 둘 이상 넘겼는데 층 없는 NestedInstance 추가 노드 — 호출자 계약
// 위반) InvalidArgument, 추가 노드 NodeGuid가 주 층 빈 경로
// NodeGuid 또는 주 층 경로 머리와 같음 InvalidArgument(rejection = PrefabDuplicateNodeGuid,
// 15.17절) — 모두 로그를 남긴다. 시험이 직접 부르므로 내보낸다(공개 헤더에는 없다).
ROCKS_PREFAB_API Result<void> BuildOverridePlan(Span<const OverridePlanLayer> layers,
                                                TypeRegistry& types, const PrefabOverrideSet& set,
                                                bool cooked, OverridePlan& out,
                                                AssetDiagnosticCode& rejection) noexcept;

// 인스턴스 하나의 적용 문맥이다(afterApply user). issues가 null이면 진단을 자기 목록에 모으고
// LogLocalIssues가 로그로 남긴다. nodeInfo는 원형 노드 정보, requiredHooks는 추가 노드 Required
// 검사 hooks다(13.6.3절 — spawn의 것). cooked면 EditorOnly 경로·멤버를 걷어 내고 고아·검토 항목을
// InvalidArgument로 거부한다(13.6.4절).
class OverrideApply {
public:
    OverrideApply(Allocator& allocator, ObjectRegistry& registry, ObjectAccessContext access,
                  const OverridePlan& plan, Span<const PrefabNodeInfo> nodeInfo,
                  uint32 skippedFlags, bool cooked, FieldCodecHooks* requiredHooks,
                  Array<PrefabOverrideIssue>* issues) noexcept;

    // 실패 진단 코드다(PathInvalid 등 — 진단 없는 실패는 None).
    AssetDiagnosticCode FailureCode() const noexcept {
        return failure_;
    }

    // 고아·검토 항목을 cooked에서도 거부하지 않고 진단만 남긴다
    // (SpawnPrefabParams::acceptStaleOverrides). 적용 전에 부른다.
    void AcceptStaleEntries() noexcept {
        rejectStale_ = false;
    }

    // 진단 경로 번호 표다(spawn은 원형 NodePaths() — 실효 노드가 그 길이 미만이면 그 번호, 추가
    // 노드는 0, MissingNode는 PrefabIssueNoPath, Docs/Design/Prefab 15.27절 PF6d3). 펼치기는 두지
    // 않는다(0 — 층 경로는 PrefabArchetypeLayer.path). 적용 전에 둔다.
    void SetNodePaths(Span<const uint32> nodePaths) noexcept {
        nodePaths_ = nodePaths;
    }

    // 자기 목록에 모은 진단을 종류·코드마다 Warning 한 줄로 남긴다(수신자가 있으면 아무것도 하지
    // 않는다).
    void LogLocalIssues(AssetId asset) const noexcept;

    // 실효 노드 node의 NodeGuid다(원형 노드 정보 → 추가 노드 주소 — 13.6.3절). node는 실효 노드 수
    // 미만이어야 한다.
    Guid NodeGuid(usize node) const noexcept;

    // 실효 노드 node의 본문 값 진단을 남긴다({PrefabReferenceToRemovedNode, Removed,
    // PrefabOverrideBodyEntry, NodeGuid} — 13.6.2절). 노드마다 한 번이다(참조·SoftEntityId 값이
    // 여럿이어도). 오류: node가 실효 노드 밖이면 InvalidArgument, 할당 실패.
    Result<void> AddBodyIssue(usize node) noexcept;

    // stage(층 layer 원형을 삭제 표지로 올린 그래프들)에서 삭제 노드를 가리키던 값이 있는 남은
    // 노드마다 본문 진단을 남긴다(PrefabGraphStage::RemovedReferences — 그래프 안 참조와 삭제
    // 노드를 가리키는 import, 이벤트 바인딩 대상 포함, 실효 노드 번호는 층 시작 번호를 더한 원형
    // 번호 — Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E5). 오류: layer가 층 수
    // 밖이거나 stage 노드 수가 그 층 원형 노드 수와 다르면 InvalidArgument(계약 위반), 요약 조회,
    // 할당 실패.
    Result<void> ReportBodyReferences(const PrefabGraphStage& stage, uint32 layer = 0) noexcept;

    // afterApply 밖에서 적용한다(펼치기 — 묶음의 층이 모두 staged인 뒤, 15.16절): nodes는 층
    // 순서대로 이어 붙인 층 Stage 노드(plan.archetypeCount 개)다. AfterApply와 같은 일을 한다.
    // 오류: nodes 수가 plan.archetypeCount와 다르면 InvalidArgument(계약 위반), 그 밖은
    // AfterApply와 같다.
    Result<void> ApplyStaged(ConstructionContext& transaction,
                             Span<const ObjectHandle> nodes) noexcept;

    // 실효 노드다(원형 Stage 노드 + 추가 노드 — 만들지 않은 노드는 null). afterApply 뒤에 있다.
    Span<const ObjectHandle> EffectiveNodes() const noexcept {
        return effective_.View();
    }

    // 추가 노드 handle이다(set.added 순서 — 만들지 않은 노드는 null). afterApply 뒤에 있다.
    Span<const ObjectHandle> AddedNodes() const noexcept {
        return added_.View();
    }

    // 추가 노드 index를 흡수한 실효 노드 번호다(Docs/Design/Prefab 16.28.7절 — 흡수하지 않았으면
    // MissingNode). 흡수한 추가 노드는 AddedNodes()가 null이고 그 원형 노드에 Record를 적용했다.
    // afterApply 뒤에 있다.
    uint32 AbsorbedNode(uint32 index) const noexcept {
        return index < absorbed_.Size() ? absorbed_[index] : MissingNode;
    }

    // 추가 노드 index의 흡수 후보 실효 노드 번호다(계획 — 없으면 MissingNode).
    uint32 AbsorbCandidate(uint32 index) const noexcept {
        return index < plan_.added.Size() ? plan_.added[index].absorb : MissingNode;
    }

    // 추가 노드 index의 Entity를 같은 주소의 원형 노드가 가진다(주 층 빈 경로 흡수 후보 —
    // 16.29.8절). 그러면 흡수하지 못해(타입·Outer 다름 — 고아) 만들지 않았어도 그 Entity를 지우기
    // 대응에 넣지 않는다(원형 노드와 겹친다). 중첩 경로·층 후보는 Entity가 달라 평소처럼 지운다.
    bool AbsorbKeepsEntity(uint32 index) const noexcept {
        return index < plan_.added.Size() && plan_.added[index].absorb != MissingNode &&
               plan_.added[index].absorbKeepsEntity;
    }

    // 추가 Object index가 만든 선언 subobject handle이다(소유 타입 Schema().subobjects 순서 —
    // 만들지 않았거나 Object가 아니면 빈 목록, Docs/Design/Prefab 15.20절). afterApply 뒤에 있다.
    // index는 set.added 수 미만이어야 한다(밖이면 빈 목록).
    Span<const ObjectHandle> AddedSubobjects(uint32 index) const noexcept;

    // 이 적용이 진단 수신 목록에 더한 진단마다 실효 노드 번호다(더한 순서 — 원형 노드 주소가 지금
    // 원형에 없으면 MissingNode, 추가 노드는 만들지 않았어도 그 실효 번호, 15.20절 — 펼치기가 진단
    // 경로 번호를 정한다).
    Span<const uint32> IssueNodes() const noexcept {
        return issueNodes_.View();
    }

    // 적용하지 못한 항목이다(Docs/Design/Prefab 16.6절 — 고아·형식 불일치·검토·부모 없는 추가
    // 진단을 받은 항목, (kind, entry) 순·중복 없음). 진단 수신 목록이 없어도 채운다. spawn이 추적
    // 항목 PrefabInstanceRecord::unapplied로 옮긴다.
    Span<const PrefabOverrideEntryRef> Unapplied() const noexcept {
        return unapplied_.View();
    }

    // WorldBodyLoadOptions::afterApply 콜백이다(user = OverrideApply).
    static Result<void> AfterApply(ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                                   void* user) noexcept;

private:
    struct EntryRef {
        PrefabOverrideEntryKind kind = PrefabOverrideEntryKind::Value;
        uint32 index = 0;
    };

    // 추가 Object 하나가 만든 선언 subobject의 created_ 안 자리다(start부터 count개).
    struct CreatedRange {
        uint32 start = 0;
        uint32 count = 0;
    };

    // 주소의 실효 노드 번호다(원형 노드 주소는 plan.nodes — 없으면 MissingNode, 추가 노드는 원형
    // 노드 수 뒤 추가 순).
    uint32 EffectiveOf(uint32 address) const noexcept;
    // 진단 하나를 수신 목록에 더하고 그 실효 노드 번호를 기억한다.
    Result<void> PushIssue(const PrefabOverrideIssue& issue, uint32 node) noexcept;

    static Result<ObjectHandle> ResolveReference(uint32 wire, bool weak, void* user) noexcept;

    Result<void> Run(ConstructionContext& transaction, Span<const ObjectHandle> nodes) noexcept;
    // 추가 노드를 주소 순으로 만든다(13.6.3절 — 부모 없음·고아·이름 겹침 진단).
    Result<void> CreateAdded(ConstructionContext& transaction) noexcept;
    // 추가 노드 index의 Outer 아래에서 겹치지 않는 이름을 정한다(겹치면 _<n>과 진단).
    Result<void> ChooseName(ConstructionContext& transaction, ObjectHandle outer, uint32 index,
                            String& name) noexcept;
    // 만든 추가 노드의 Record를 쓰고 추가 Actor의 entityGuid를 NodeGuid로 둔다. 추가 루트의 root
    // component Record에 relativeTransform·부착 부모가 있으면 InvalidArgument·PathInvalid(P4-D10).
    Result<void> ApplyAddedRecords(ConstructionContext& transaction) noexcept;
    // 주소의 지금 handle이다(원형 노드면 Stage 노드, 추가 노드면 만든 handle 또는 흡수한 원형
    // 노드 — 없으면 null).
    ObjectHandle HandleOf(uint32 address) const noexcept;
    // 추가 노드 index의 객체다(만든 handle 또는 흡수한 원형 노드 — 없으면 null).
    ObjectHandle AddedObject(uint32 index) const noexcept;
    // 값 Record 적용 오류를 항목 결과로 바꾼다(고아·형식 불일치 진단, 규칙 위반 거부).
    Result<void> ApplyRecordResult(Result<void> applied, EntryRef entry, uint32 address,
                                   const char* what) noexcept;
    // 항목 대상 노드를 푼다: 적용할 handle(대상이 없거나 검토면 null — 진단을 남겼다)과 lease.
    Result<ObjectHandle> Target(ConstructionContext& transaction, uint32 address, EntryRef entry,
                                TypeLease& lease) noexcept;
    Result<void> ApplyValue(ConstructionContext& transaction, uint32 index) noexcept;
    Result<void> ApplyKey(ConstructionContext& transaction, uint32 index) noexcept;
    // 값 항목 적용 전 staged 상태로 최상위 root 집합(roots_)을 만든다(13.6.1절 — 원형 기준).
    Result<void> CollectTopRoots(ConstructionContext& transaction) noexcept;
    // P4-D10 단위인지다(Actor entityGuid, 최상위 root의 relativeTransform·attachParent).
    bool SpawnOwnedUnit(ObjectHandle node, Span<const Guid> path) const noexcept;
    Result<void> AddIssue(AssetDiagnosticCode code, EntryRef entry, uint32 address) noexcept;
    Result<void> Reject(ErrorCode error, AssetDiagnosticCode code) noexcept;

    Allocator& allocator_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    const OverridePlan& plan_;
    Span<const PrefabNodeInfo> info_;
    uint32 skippedFlags_ = 0;
    // 고아·검토 항목이 적용을 거부하는지다(Cooked 구성이면 참으로 시작한다).
    bool rejectStale_ = false;
    // 걷어 내는 필드 플래그다(Cooked면 EditorOnly, 아니면 0).
    uint32 editorFlags_ = 0;
    FieldCodecHooks* requiredHooks_ = nullptr;
    Array<PrefabOverrideIssue>* sink_ = nullptr;
    Array<PrefabOverrideIssue> local_;
    AssetDiagnosticCode failure_{};
    // 참조 풀기가 쓰는 지금 항목과 노드 handle이다. pending_은 지금 값 항목이 사라진 노드를
    // 가리킨 참조 주소다(항목이 적용되면 진단으로 확정한다).
    EntryRef current_;
    Span<const ObjectHandle> nodes_;
    Array<uint32> pending_;
    // 추가 노드 handle(set.added 순서), 만든 객체 전부(Object 노드와 그 선언 subobject — Required
    // 검사 대상), 실효 노드(원형 + 추가)다.
    Array<ObjectHandle> added_;
    Array<ObjectHandle> created_;
    Array<ObjectHandle> effective_;
    // set.added 순서의 흡수한 실효 노드 번호다(AbsorbedNode — 흡수하지 않았으면 MissingNode).
    Array<uint32> absorbed_;
    // set.added 순서의 선언 subobject 자리(created_ 안)와 진단마다 실효 노드 번호다.
    Array<CreatedRange> addedSubobjects_;
    Array<uint32> issueNodes_;
    // 적용하지 못한 항목 표다(Unapplied — 정렬·중복 없음).
    Array<PrefabOverrideEntryRef> unapplied_;
    // 진단 경로 번호 표다(SetNodePaths — 비면 늘 0).
    Span<const uint32> nodePaths_;
    // 이름 겹침 접미의 다음 후보다(키 = 부모 주소·Name — ChooseName이 같은 이름 k개를 선형으로
    // 정한다).
    HashMap<Guid, uint32> suffixes_;
    // 최상위 root다(CollectTopRoots가 값 항목 적용 전에 만든다).
    HashSet<ObjectHandle> roots_;
    // 본문 진단을 낸 실효 노드 표지다(실효 노드 수 — AddBodyIssue가 처음 부를 때 만든다).
    Array<uint8> bodyReported_;
    // P4-D10 필드 ID다(생성자에서 리플렉션으로 찾는다).
    Guid entityGuidField_;
    Guid attachParentField_;
};

// graph Required 검사 진단(RequiredMissing)을 실패로 바꾸는 hooks다(13.6절 2 — spawn은 늘 준다).
// 형이 바뀐 저장 필드 보고(RetypedField)는 센다(Docs/Design/Prefab 16.41절 H6 — Validate만 기록
// 중이라 그래프 여럿의 합이 값 수다. Reject면 보고 뒤 해석이 실패한다).
class SpawnRequiredHooks final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override;

    uint32 retypedFields = 0;
    // 일부만 만드는 동안의 부품이다. 만들지 않은 것 때문에 빈 Required는 실패가 아니다. 서버에는
    // 있는 Actor를 받는 쪽이 만들지 못하게 하지 않는다(Docs/Design/GameNetworking 6.59절).
    const PrefabGraphStage* partial = nullptr;
    // 사라진 선언 부분을 가리키다 빈 필수 필드가 원형에 있다(PrefabArchetype::EmptiedRequired). 빈
    // 필수 필드를 Warning으로 알리고 계속한다.
    bool emptiedRequired = false;
};

} // namespace rocks::prefab_override_apply
