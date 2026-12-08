#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Object/ConstructionContext.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabSpawn.h>
#include <WorldBody/WorldBody.h>

// override를 담은 spawn의 적용 단계다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.6절 PF4d — spawn
// 내부). PrefabSpawn.cpp가 Stage의 afterApply로 건다. Game 스레드(World registry 소유 스레드)
// 전용이다.
namespace rocks::prefab_override_apply {

// 지금 원형에 없는 원형 노드 주소의 표지다(사라진 노드).
inline constexpr uint32 MissingNode = NumericLimits<uint32>::Max();

// 집합 하나의 원형 대응이다(묶음 안 같은 집합 포인터는 대응 하나를 나눈다).
struct OverridePlan {
    explicit OverridePlan(Allocator& allocator) noexcept
        : nodes(allocator), skip(allocator), roots(allocator) {
    }

    const PrefabOverrideSet* set = nullptr;
    // 원형 노드 주소 k(1..archetypeNodes)마다 지금 원형 노드 번호다(없으면 MissingNode).
    Array<uint32> nodes;
    // 삭제 표지다(원형 노드 수 byte — WorldBodyLoadOptions::skipNodes, 삭제가 없으면 비었다).
    Array<uint8> skip;
    // 실효 원형 루트다(원형 Roots() 순서에서 삭제한 루트를 뺐다 — 13.6.2절).
    Array<uint32> roots;
};

// set(검증한 집합)의 원형 노드 주소를 archetype 노드 번호로 풀고 삭제 표지·실효 루트를 만든다
// (13.6절 1·13.6.2절). 오류: 선언 subobject 노드 삭제·실효 루트 0개 InvalidArgument(rejection =
// PrefabRemoveNotAllowed — 로그를 남긴다), 할당 실패.
Result<void> BuildOverridePlan(const PrefabArchetype& archetype, const PrefabOverrideSet& set,
                               OverridePlan& out, AssetDiagnosticCode& rejection) noexcept;

// 인스턴스 하나의 적용 문맥이다(afterApply user). issues가 null이면 진단을 자기 목록에 모으고
// LogLocalIssues가 로그로 남긴다.
class OverrideApply {
public:
    OverrideApply(Allocator& allocator, ObjectRegistry& registry, ObjectAccessContext access,
                  const OverridePlan& plan, uint32 skippedFlags,
                  Array<PrefabOverrideIssue>* issues) noexcept;

    // 실패 진단 코드다(PathInvalid 등 — 진단 없는 실패는 None).
    AssetDiagnosticCode FailureCode() const noexcept {
        return failure_;
    }

    // 자기 목록에 모은 진단을 종류·코드마다 Warning 한 줄로 남긴다(수신자가 있으면 아무것도 하지
    // 않는다).
    void LogLocalIssues(AssetId asset) const noexcept;

    // 원형 노드 node(nodeInfo 위치)의 본문 값 진단을 남긴다({PrefabReferenceToRemovedNode, Removed,
    // PrefabOverrideBodyEntry, NodeGuid} — 13.6.2절). 노드마다 한 번이다(참조·SoftEntityId 값이
    // 여럿이어도). 오류: node가 nodeInfo 밖이면 InvalidArgument, 할당 실패.
    Result<void> AddBodyIssue(Span<const PrefabNodeInfo> nodeInfo, usize node) noexcept;

    // stage(삭제 표지로 Stage한 본문)에서 삭제 노드를 가리키던 값이 있는 남은 노드마다 본문 진단을
    // 남긴다(GraphNodeSummary::removedReferences — 이벤트 바인딩 대상 포함). nodeInfo는 원형 노드
    // 정보다. 오류: stage 노드 수가 nodeInfo와 다르면 InvalidArgument(계약 위반), 요약 조회, 할당
    // 실패.
    Result<void> ReportBodyReferences(const WorldBodyStage& stage,
                                      Span<const PrefabNodeInfo> nodeInfo) noexcept;

    // WorldBodyLoadOptions::afterApply 콜백이다(user = OverrideApply).
    static Result<void> AfterApply(ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                                   void* user) noexcept;

private:
    struct EntryRef {
        PrefabOverrideEntryKind kind = PrefabOverrideEntryKind::Value;
        uint32 index = 0;
    };

    static Result<ObjectHandle> ResolveReference(uint32 wire, bool weak, void* user) noexcept;

    Result<void> Run(ConstructionContext& transaction, Span<const ObjectHandle> nodes) noexcept;
    // 항목 대상 노드를 푼다: 적용할 handle(대상이 없거나 검토면 null — 진단을 남겼다)과 lease.
    Result<ObjectHandle> Target(ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                                uint32 address, EntryRef entry, TypeLease& lease) noexcept;
    Result<void> ApplyValue(ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                            uint32 index) noexcept;
    Result<void> ApplyKey(ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                          uint32 index) noexcept;
    // P4-D10 단위인지다(Actor entityGuid, 최상위 root의 relativeTransform·attachParent).
    Result<bool> SpawnOwnedUnit(ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                                ObjectHandle node, Span<const Guid> path) noexcept;
    Result<void> AddIssue(AssetDiagnosticCode code, EntryRef entry, uint32 address) noexcept;
    Result<void> Reject(ErrorCode error, AssetDiagnosticCode code) noexcept;

    Allocator& allocator_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    const OverridePlan& plan_;
    uint32 skippedFlags_ = 0;
    Array<PrefabOverrideIssue>* sink_ = nullptr;
    Array<PrefabOverrideIssue> local_;
    AssetDiagnosticCode failure_ = AssetDiagnosticCode::None;
    // 참조 풀기가 쓰는 지금 항목과 노드 handle이다. pending_은 지금 값 항목이 사라진 노드를
    // 가리킨 참조 주소다(항목이 적용되면 진단으로 확정한다).
    EntryRef current_;
    Span<const ObjectHandle> nodes_;
    Array<uint32> pending_;
    // 인스턴스 Actor들의 root component다(SpawnOwnedUnit이 처음 필요할 때 만든다).
    HashSet<ObjectHandle> roots_;
    bool rootsReady_ = false;
    // 본문 진단을 낸 원형 노드 표지다(nodeInfo 크기 — AddBodyIssue가 처음 부를 때 만든다).
    Array<uint8> bodyReported_;
    // P4-D10 필드 ID다(생성자에서 리플렉션으로 찾는다).
    Guid entityGuidField_;
    Guid relativeTransformField_;
    Guid attachParentField_;
};

// graph Required 검사 진단(RequiredMissing)을 실패로 바꾸는 hooks다(13.6절 2 — spawn은 늘 준다).
class SpawnRequiredHooks final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override;
};

} // namespace rocks::prefab_override_apply
