#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Meta/EditorMetadata.h>
#include <Object/ObjectAccessContext.h>
#include <Object/OverrideSet.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabResolve.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <Platform/Fatal.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabOverrideCollect.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>

#include "PrefabNodeJudge.h"
#include "PrefabOverrideCarry.h"
#include "PrefabOverrideOrder.h"

// 프리팹 override 수집이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.7.1절 PF4e1 원형
// 노드, 13.7.2절 PF4e3 추가 노드, 명시 항목은 13.8.1절 PF4e2). 노드마다 인스턴스·본문·기준 Record를
// 한 번씩 열고(RecordUnitIndex) override 단위마다 byte로 비교한다.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabCollect{"Prefab"};
// 노드 하나에서 건너뛰는 최상위 필드 수의 상한이다(소유 목록·entityGuid·relativeTransform·
// attachParent).
constexpr usize MaxSkippedFields = 4;

// Event 바인딩 판정 인코딩에서 표 밖 대상의 번호다(0이 아니면 바인딩이 있다 — 기록하지 않는다).
constexpr uint32 ExternalBindingNumber = NumericLimits<uint32>::Max();

// 실효 이름(도구 이름, 없으면 C++ 이름)이 name인 필드의 ID다. 생성 스키마라 늘 있다 — 없으면
// Fatal(P4-D10 건너뛰기가 조용히 꺼지지 않게).
Guid FindFieldId(Span<const FieldSchema> fields, StringView name) noexcept {
    for (const FieldSchema& field : fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("Prefab collect: reflected field missing from generated schema");
}

const FieldSchema* FindField(const TypeSchema& schema, const Guid& id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

bool AllZero(Span<const uint8> payload) noexcept {
    for (const uint8 byte : payload) {
        if (byte != 0) {
            return false;
        }
    }

    return true;
}

bool PathLess(Span<const Guid> left, Span<const Guid> right) noexcept {
    const usize count = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < count; ++index) {
        if (GuidLess(left[index], right[index])) {
            return true;
        }

        if (GuidLess(right[index], left[index])) {
            return false;
        }
    }

    return left.Size() < right.Size();
}

bool SamePath(Span<const Guid> left, Span<const Guid> right) noexcept {
    return !PathLess(left, right) && !PathLess(right, left);
}

// 수집 한 번의 상태다.
class Collector {
public:
    Collector(Allocator& allocator, World& world, const PrefabArchetype& archetype,
              const PrefabCollectInput& input, PrefabOverrideSet& out,
              Array<PrefabOverrideIssue>& issues) noexcept
        : allocator_(allocator), world_(world), registry_(world.Objects()), access_(world.Access()),
          archetype_(archetype), input_(input), out_(out), issues_(issues), table_(allocator),
          records_(allocator), alive_(allocator), lost_(allocator), expected_(allocator),
          numbers_(allocator), entities_(allocator), topRoots_(allocator),
          detachedRoots_(allocator), instanceIndex_(allocator), bodyIndex_(allocator),
          baseIndex_(allocator), explicitUsed_(allocator), nodeGuids_(allocator),
          removedActors_(allocator), excluded_(allocator), addedHandles_(allocator),
          addedLeases_(allocator), addedRootComponents_(allocator), removedArchetype_(allocator),
          carry_(allocator, registry_.Types(), archetype, input.carried, input.instanceGuid) {
        entityGuidField_ = FindFieldId(GeneratedType<Actor>::Schema().fields, "entityGuid");
        rootComponentField_ = FindFieldId(GeneratedType<Actor>::Schema().fields, "rootComponent");
        relativeTransformField_ =
            FindFieldId(GeneratedType<SceneComponent>::Schema().fields, "relativeTransform");
        attachParentField_ =
            FindFieldId(GeneratedType<SceneComponent>::Schema().fields, "attachParent");
        softEntityField_ = FindFieldId(GeneratedType<SoftEntityId>::Schema().fields, "entity");
    }

    Result<void> Run(AssetDiagnosticCode& code) noexcept;

    // 주소 번호 대응(handle → 주소 번호)이다 — Run 성공 뒤 수집 입력의 numbers로 옮긴다.
    HashMap<ObjectHandle, uint32>& Numbers() noexcept {
        return numbers_;
    }

    // 경로 frame과 다른 앵커 frame을 가진 앵커 root 수다(Run 뒤 — 수집 입력 frameMismatches로).
    usize FrameMismatches() const noexcept {
        return frameMismatches_;
    }

    // 원형 최상위 root의 out 주소 번호를 오름차순으로 낸다(Run 성공 뒤 — Numbers()를 옮기기 전).
    Result<void> EmitTopRoots(Array<uint32>& out) const noexcept {
        out.Clear();
        for (usize node = 0; node < input_.nodes.Size(); ++node) {
            const ObjectHandle handle = input_.nodes[node];
            if (handle.IsNull() || !topRoots_.Contains(handle)) {
                continue;
            }

            const uint32* number = numbers_.Find(handle);
            if (number == nullptr) {
                Log::Error(LogPrefabCollect,
                           "Prefab collect top root node {Node} has no address number", node);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto pushed = out.TryPushBack(*number); !pushed) {
                return pushed;
            }
        }

        out.Sort();
        return Result<void>::Success();
    }

private:
    Result<void> CheckNodes(AssetDiagnosticCode& code) noexcept;
    Result<void> CollectRemoved(AssetDiagnosticCode& code) noexcept;
    // 입력 틀이 살아 있는 Actor 노드의 entityGuid와 맞는지 본다.
    Result<void> CheckEntityFrame() noexcept;
    Result<void> BuildTables() noexcept;
    // spawned의 NestedInstance 추가 노드를 그 상대 순서로 추가 노드 맨 앞에 그대로 낸다(층 원형 —
    // Docs/Design/Prefab 15.29.15절, 객체가 없어 handle은 null·lease는 빈다).
    Result<void> EmitNestedInstances() noexcept;
    // 추가 노드를 모아 주소 표·번호에 더한다(13.7.2절).
    Result<void> CollectAdded(AssetDiagnosticCode& code) noexcept;
    // handle을 추가 노드로 더한다. node가 0이면 NodeGuid를 정한다(선언 subobject는 파생 식, 그
    // 밖은 guids 콜백).
    Result<void> AddNode(ObjectHandle handle, Guid node, AssetDiagnosticCode& code) noexcept;
    // 대응 항목·추가 루트 handle이 PrefabNode 출처(이 인스턴스 표에 없는 원형 노드 — 다른
    // 인스턴스)면 InvalidArgument다(14.4절).
    Result<void> RejectForeignPrefabNode(ObjectHandle handle) noexcept;
    // handle이 살아 있고 World 파괴 요청이 아닌지다.
    Result<bool> IsLive(ObjectHandle handle, const TypeLease& lease) noexcept;
    // 실효 루트(살아 있는 원형 루트·추가 루트)가 하나 이상인지 본다.
    Result<void> CheckRooted(AssetDiagnosticCode& code) noexcept;
    // 최상위 root(원형 기준)를 정하고 원형 최상위 root를 노드에 붙인 변경을 진단한다.
    Result<void> FindTopRoots() noexcept;
    // 앵커 있는 원형 root(원형 노드 node)의 앵커 frame이 그 노드 경로 frame
    // (MakePrefabPathAnchorFrame)과 다른지 보고 다르면 센다(15.27절 PF6d3 리뷰 반영 — 그 relative는
    // 다른 공간 값이라 다시 spawn하면 다른 자리에 놓인다). 앵커가 없으면 아무것도 안 한다.
    Result<void> CheckAnchorFrame(ObjectHandle root, usize node) noexcept;
    // 인스턴스 root component의 지금 부착 부모다.
    Result<ObjectHandle> InstanceParent(ObjectHandle root) noexcept;
    // 추가 노드 index의 Record를 만든다(Event 바인딩은 진단).
    Result<void> CollectAddedRecord(usize index, AssetDiagnosticCode& code) noexcept;
    Result<void> CollectNode(usize node, AssetDiagnosticCode& code) noexcept;
    Result<void> CompareUnit(Span<const Guid> unit) noexcept;
    // 원형 값이 지운 노드를 가리키고 인스턴스 값이 null·빈 값인지다(PF5 14.3절 — 되돌리기가 쓰는
    // 값과 같다고 본다). 단일 참조(강한·weak — 번호)와 SoftEntityId(지운 Actor 노드의 NodeGuid)만
    // 본다(참조 원소 컨테이너는 되돌리기도 다루지 않는다).
    Result<bool> RemovedTargetCleared(Span<const Guid> unit, const FieldSchema& top,
                                      const RecordUnit& archetype,
                                      const RecordUnit& instance) noexcept;
    Result<void> CompareKeys(Span<const Guid> unit, const FieldSchema& field,
                             const RecordUnit& instance, const RecordUnit* archetype) noexcept;
    Result<void> CompareEvents() noexcept;
    // 원형 노드 node의 참조 field 원형 값(번호 — 0은 null)이다(본문 Record → 노드 기준 Record).
    Result<void> ArchetypeReference(usize node, const Guid& field, uint32& number) noexcept;
    // spawn이 원형 바인딩을 만들지 않는지다(대상 null·지운 노드·대상 타입에 함수 없음 — 13.6.2절).
    bool DroppedBySpawn(const RecordEventBinding& binding) noexcept;
    Result<void> AddBodyIssue(
        usize node, PrefabOverrideEntryKind kind = PrefabOverrideEntryKind::Value,
        AssetDiagnosticCode code = AssetDiagnosticCode::PrefabOverridePathInvalid) noexcept;
    // 추가 노드 index의 진단이다(entry = 추가 노드 위치).
    Result<void> AddAddedIssue(usize index, AssetDiagnosticCode code) noexcept;
    // unit이 지금 노드의 명시 단위면 쓴 것으로 표지하고 참이다.
    bool MarkExplicit(Span<const Guid> unit) noexcept;
    // 지금 노드의 명시 key를 기록하고 쓰지 못한 명시 단위·key를 진단한다(13.8.1절).
    Result<void> CollectExplicit() noexcept;
    // 같은 필드의 명시 key explicitKeys_[begin, end)를 기록한다(쓰지 못한 key 수는 unusableKeys에
    // 더한다).
    Result<void> CollectExplicitField(usize begin, usize end, usize& unusableKeys) noexcept;
    Result<void> ArchetypeUnit(Span<const Guid> path, RecordUnit& unit, bool& found) noexcept;
    Result<void> AddValue(Span<const Guid> path, const RecordUnit& unit) noexcept;
    Result<void> AddKey(Span<const Guid> path, uint32 keyKind, Span<const uint8> key, bool removed,
                        uint32 valueWire, Span<const uint8> value) noexcept;
    Result<void> AddTypeVersion(const TypeSchema& schema) noexcept;
    void Sort() noexcept;
    Result<void> ReportEditScope() noexcept;

    // 옮긴 값·key의 정렬 열쇠 사본이다(carriedOut — 값은 주소·경로, key는 주소·경로·종류·key만
    // 채운다).
    struct CarriedKeys {
        explicit CarriedKeys(Allocator& allocator) noexcept : values(allocator), keys(allocator) {
        }

        Array<PrefabValueOverride> values;
        Array<PrefabKeyOverride> keys;
    };

    // 합친 뒤 끝 [normalValues, ...)·[normalKeys, ...)의 옮긴 항목 열쇠를 out에 복사한다.
    Result<void> KeepCarriedKeys(usize normalValues, usize normalKeys, CarriedKeys& out) noexcept;
    // 정렬 뒤 옮긴 항목 위치를 input_.carriedOut에 낸다(추가 노드는 [normalAdded, ...)).
    Result<void> EmitCarried(const CarriedKeys& carried, usize normalAdded) noexcept;

    static Result<uint32> Number(ObjectHandle target, bool weak, void* user) noexcept;
    // Event 바인딩 판정용 번호다(표 밖 대상도 실패 대신 ExternalBindingNumber — 바인딩이 있다).
    static Result<uint32> EventNumber(ObjectHandle target, bool weak, void* user) noexcept;
    static Result<Guid> NormalizeEntity(Guid value, void* user) noexcept;
    // 지운 원형 Actor 노드를 가리키면 빈 Guid, 아니면 value 그대로다.
    static Result<Guid> ClearRemovedEntity(Guid value, void* user) noexcept;
    static Result<void> VisitUnit(Span<const Guid> unit, void* user) noexcept;

    Allocator& allocator_;
    World& world_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    const PrefabArchetype& archetype_;
    const PrefabCollectInput& input_;
    PrefabOverrideSet& out_;
    Array<PrefabOverrideIssue>& issues_;
    Array<GraphNodeTableEntry> table_;
    // 원형 번호로 옮긴 record 사본이다(여러 그래프일 때 table_ record가 가리킨다 — 16.38.1절 E8).
    Array<uint8> records_;
    // 노드마다 살아 있는지(1)다.
    Array<uint8> alive_;
    // 노드마다 스크립트 재생성이 잃었는지(1)다(input lostNodes — 32.79절 c6b-D4).
    Array<uint8> lost_;
    // 노드마다 원형 노드 타입이다(Object 노드는 NodeTable 타입, 선언 subobject는 소유 타입 표).
    Array<TypeLease> expected_;
    // 살아 있는 노드 handle → 주소 번호다.
    HashMap<ObjectHandle, uint32> numbers_;
    // 원형 Actor 노드의 파생 Entity ID → NodeGuid다.
    HashMap<Guid, Guid> entities_;
    // 최상위 root(원형 Actor 노드의 root component 중 부착 부모가 노드가 아닌 것)다.
    HashSet<ObjectHandle> topRoots_;
    // 원형에서 붙어 있던 root 중 인스턴스에서 떼었고 앵커가 없는 것이다(배치를 기록하지 않는다 —
    // Docs/Design/Prefab 14.6절 PF5d3).
    HashSet<ObjectHandle> detachedRoots_;
    // 앵커 frame이 경로 frame과 다른 원형 root 수와 처음 만난 노드다(CheckAnchorFrame).
    usize frameMismatches_ = 0;
    usize firstFrameMismatch_ = 0;
    RecordUnitIndex instanceIndex_;
    RecordUnitIndex bodyIndex_;
    RecordUnitIndex baseIndex_;
    Guid entityGuidField_;
    Guid rootComponentField_;
    Guid relativeTransformField_;
    Guid attachParentField_;
    Guid softEntityField_;
    // 지금 노드의 상태다(CollectNode — 단위 visit이 읽는다).
    usize node_ = 0;
    const TypeSchema* schema_ = nullptr;
    Guid skipped_[MaxSkippedFields];
    usize skippedCount_ = 0;
    usize fieldCursor_ = 0;
    bool recorded_ = false;
    bool external_ = false;
    // 지금 인코딩이 빼낸 객체(지운 노드·모으지 않는 객체·파괴 요청)를 가리켜 0으로 썼는지다.
    bool removedReference_ = false;
    // 지금 노드의 명시 항목(13.8.1절 — 없으면 null·빈 span)과 쓴 명시 단위 표지다.
    const OverrideSet* explicitUnits_ = nullptr;
    Span<const PrefabExplicitKey> explicitKeys_;
    Array<uint8> explicitUsed_;
    // 지금 노드가 기록을 시작한 값·key 항목 위치다.
    usize valuesStart_ = 0;
    usize keysStart_ = 0;
    // 추가 노드와 겹치면 안 되는 NodeGuid다(빈 경로 원형 노드·경로 머리·추가 노드 — 15.17절).
    HashSet<Guid> nodeGuids_;
    // 지운 원형 Actor 노드의 주소 Entity다(CheckNodes 뒤 — RemovedTargetCleared가 찾는다).
    HashSet<Guid> removedActors_;
    // 모으지 않는 객체(지운 원형 노드·저장 불가·파괴 요청·원형 노드 아래 선언 subobject — 자손도
    // 뺀다)다.
    HashSet<ObjectHandle> excluded_;
    // 추가 노드 handle·타입이다(주소 순 — out_.added와 같은 위치).
    Array<ObjectHandle> addedHandles_;
    Array<TypeLease> addedLeases_;
    // 추가 루트 Actor의 root component다(Record가 배치 필드를 빼야 한다 — P4-D10).
    HashSet<ObjectHandle> addedRootComponents_;
    // 지운 원형 노드 handle이다(추가 루트로 넘기면 호출 오류).
    HashSet<ObjectHandle> removedArchetype_;
    // 옮길 고아·검토 항목이다(Docs/Design/Prefab 16.6절 PF7a1b).
    prefab_editor_detail::PrefabCarry carry_;
};

Result<void> Collector::Run(AssetDiagnosticCode& code) noexcept {
    if (auto read =
            ReadPrefabArchetypeRecords(allocator_, registry_.Types(), archetype_, table_, records_);
        !read) {
        return read;
    }

    // 원형은 해석 때 노드 정보와 NodeTable을 대조했다 — 다르면 계약 위반이다.
    if (table_.Size() != archetype_.NodeInfo().Size()) {
        platform::Fatal("Prefab collect: archetype node table differs from node info");
    }

    // 재생성 listener가 고아 override를 다 남기지 못한 인스턴스다(ScriptRuntime 32장 32.79절
    // c6b-D4).
    if (input_.carried.incomplete) {
        Log::Error(LogPrefabCollect,
                   "Prefab collect instance {Instance} lost overrides of nodes removed by a script "
                   "regeneration; spawn the instance again before collecting",
                   input_.instanceGuid);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckNodes(code); !checked) {
        return checked;
    }

    if (!lost_.TryResize(table_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize node = 0; node < table_.Size(); ++node) {
        lost_[node] = 0;
    }

    for (usize index = 0; index < input_.lostNodes.Size(); ++index) {
        const uint32 node = input_.lostNodes[index];
        if (node >= table_.Size() || (index != 0 && input_.lostNodes[index - 1] >= node)) {
            Log::Error(LogPrefabCollect,
                       "Prefab collect lost node {Node} is out of range or out of order", node);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        lost_[node] = 1;
    }

    // 빼는 객체는 수집하지 않는 객체다 — 그것을 가리키는 참조는 null과 진단(15.29.20절).
    for (const ObjectHandle removed : input_.removed) {
        if (removed.IsNull()) {
            continue;
        }

        if (auto kept = excluded_.Add(removed); !kept) {
            return Result<void>::Failure(kept.Error());
        }
    }

    // 빼는 객체는 수집 대상과 겹치지 않아야 한다(호출자 계약 — 겹치면 수집하면서 null로 쓴다).
    if (!input_.removed.IsEmpty()) {
        bool overlaps = false;
        for (const ObjectHandle node : input_.nodes) {
            overlaps = overlaps || (!node.IsNull() && excluded_.Contains(node));
        }

        for (const PrefabSpawnedNode& added : input_.added) {
            overlaps = overlaps || (!added.handle.IsNull() && excluded_.Contains(added.handle));
        }

        for (const ObjectHandle root : input_.addedRoots) {
            overlaps = overlaps || (!root.IsNull() && excluded_.Contains(root));
        }

        if (overlaps) {
            Log::Error(LogPrefabCollect,
                       "Prefab collect removed objects overlap the collected nodes, added nodes or "
                       "added roots");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (usize node = 0; node < table_.Size(); ++node) {
        // 원형 값의 SoftEntityId는 펼친 본문 frame(주소 Entity)이다(15.27절).
        if (alive_[node] == 0 && expected_[node].IsNativeA(NativeTypeKey<Actor>()) &&
            !removedActors_.Add(archetype_.NodeEntity(static_cast<uint32>(node)))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto removed = CollectRemoved(code); !removed) {
        return removed;
    }

    if (auto framed = CheckEntityFrame(); !framed) {
        return framed;
    }

    if (auto built = BuildTables(); !built) {
        return built;
    }

    // 주소 표: 원형 노드 전부(원형 순서 — 본문 참조 번호 = 주소 번호). 중첩 층 노드는 경로를
    // 지닌다(같은 prefab을 두 번 중첩해도 주소가 갈린다 — 15.27절).
    const Span<const PrefabNodeInfo> infos = archetype_.NodeInfo();
    const Span<const uint32> nodePaths = archetype_.NodePaths();
    const Span<const PrefabArchetypePath> paths = archetype_.Paths();
    for (usize node = 0; node < infos.Size(); ++node) {
        PrefabNodeAddress address(allocator_);
        address.node = infos[node].node;
        if (!address.instancePath.TryAppend(paths[nodePaths[node]].path.View()) ||
            !out_.addresses.TryPushBack(Move(address))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 옮길 항목의 원형에 없는 원형 주소는 추가 노드 번호를 매기기 전에 원형 부분 끝에 둔다(뒤에
    // 넣으면 추가 노드 번호가 밀려 payload 참조가 다른 노드를 가리킨다 — 16.6절 규칙 3).
    if (auto prepared = carry_.Prepare(out_); !prepared) {
        return prepared;
    }

    out_.archetypeNodes = static_cast<uint32>(out_.addresses.Size());
    if (auto layered = EmitNestedInstances(); !layered) {
        return layered;
    }

    if (auto added = CollectAdded(code); !added) {
        return added;
    }

    if (auto found = FindTopRoots(); !found) {
        return found;
    }

    if (auto rooted = CheckRooted(code); !rooted) {
        return rooted;
    }

    for (usize node = 0; node < table_.Size(); ++node) {
        if (alive_[node] == 0) {
            continue;
        }

        if (auto collected = CollectNode(node, code); !collected) {
            return collected;
        }
    }

    for (usize index = 0; index < out_.added.Size(); ++index) {
        if (out_.added[index].kind == PrefabAddedNodeKind::NestedInstance) {
            continue;
        }

        if (auto recorded = CollectAddedRecord(index, code); !recorded) {
            return recorded;
        }
    }

    Sort();
    if (auto reported = ReportEditScope(); !reported) {
        return reported;
    }

    // 옮긴 항목은 편집 범위 검사 뒤에 합친다(처음 수집 때 판정했다 — 16.6절 규칙 2).
    prefab_editor_detail::PrefabCarryNodes carryNodes;
    carryNodes.archetypeTypes = expected_.View();
    carryNodes.alive = alive_.View();
    carryNodes.lost = lost_.View();
    carryNodes.addedTypes = addedLeases_.View();
    const usize normalValues = out_.values.Size();
    const usize normalKeys = out_.keys.Size();
    const usize normalAdded = out_.added.Size();
    if (auto merged = carry_.Merge(out_, carryNodes, issues_); !merged) {
        return merged;
    }

    // 옮긴 값·key는 끝에 붙었다 — 정렬이 섞기 전에 열쇠를 남겨 정렬 뒤 위치를 찾는다.
    CarriedKeys carried(allocator_);
    if (input_.carriedOut != nullptr) {
        if (auto kept = KeepCarriedKeys(normalValues, normalKeys, carried); !kept) {
            return kept;
        }
    }

    Sort();
    if (input_.carriedOut != nullptr) {
        return EmitCarried(carried, normalAdded);
    }

    return Result<void>::Success();
}

Result<void> Collector::KeepCarriedKeys(usize normalValues, usize normalKeys,
                                        CarriedKeys& out) noexcept {
    if (!out.values.TryReserve(out_.values.Size() - normalValues) ||
        !out.keys.TryReserve(out_.keys.Size() - normalKeys)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = normalValues; index < out_.values.Size(); ++index) {
        const PrefabValueOverride& source = out_.values[index];
        PrefabValueOverride copy(allocator_);
        copy.address = source.address;
        if (!copy.path.TryAppend(source.path.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)out.values.TryPushBack(Move(copy));
    }

    for (usize index = normalKeys; index < out_.keys.Size(); ++index) {
        const PrefabKeyOverride& source = out_.keys[index];
        PrefabKeyOverride copy(allocator_);
        copy.address = source.address;
        copy.keyKind = source.keyKind;
        if (!copy.path.TryAppend(source.path.View()) || !copy.key.TryAppend(source.key.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)out.keys.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

Result<void> Collector::EmitCarried(const CarriedKeys& carried, usize normalAdded) noexcept {
    Array<PrefabOverrideEntryRef>& refs = *input_.carriedOut;
    refs.Clear();
    if (!refs.TryReserve(carried.values.Size() + carried.keys.Size() + out_.added.Size() -
                         normalAdded)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 정렬 순서(Sort와 같은 비교)에서 열쇠의 위치다(옮긴 항목은 평소 결과와 겹치면 버려졌다).
    // 찾지 못하면 정렬·병합 계약 위반이다.
    auto missing = []() noexcept {
        platform::Fatal("Prefab collect: a carried entry disappeared while sorting");
    };

    for (const PrefabValueOverride& wanted : carried.values) {
        const usize at =
            algo::LowerBound(out_.values.View(), wanted, prefab_editor_detail::ValueOverrideLess);
        if (at == out_.values.Size() ||
            prefab_editor_detail::ValueOverrideLess(wanted, out_.values[at])) {
            missing();
        }

        (void)refs.TryPushBack(
            PrefabOverrideEntryRef{PrefabOverrideEntryKind::Value, static_cast<uint32>(at)});
    }

    for (const PrefabKeyOverride& wanted : carried.keys) {
        const usize at =
            algo::LowerBound(out_.keys.View(), wanted, prefab_editor_detail::KeyOverrideLess);
        if (at == out_.keys.Size() ||
            prefab_editor_detail::KeyOverrideLess(wanted, out_.keys[at])) {
            missing();
        }

        (void)refs.TryPushBack(
            PrefabOverrideEntryRef{PrefabOverrideEntryKind::Key, static_cast<uint32>(at)});
    }

    // 추가 노드는 정렬하지 않는다(주소 순 — 옮긴 추가 노드는 평소 추가 노드 뒤).
    for (usize index = normalAdded; index < out_.added.Size(); ++index) {
        (void)refs.TryPushBack(
            PrefabOverrideEntryRef{PrefabOverrideEntryKind::Added, static_cast<uint32>(index)});
    }

    refs.Sort([](const PrefabOverrideEntryRef& left, const PrefabOverrideEntryRef& right) noexcept {
        return left < right;
    });
    return Result<void>::Success();
}

Result<void> Collector::CheckNodes(AssetDiagnosticCode&) noexcept {
    return prefab_editor_detail::JudgePrefabNodes(world_, access_, table_.View(), input_.nodes,
                                                  expected_, alive_);
}

Result<void> Collector::CollectRemoved(AssetDiagnosticCode& code) noexcept {
    for (usize node = 0; node < table_.Size(); ++node) {
        // 재생성이 잃은 노드는 사용자가 지운 것이 아니다(32.79절 c6b-D4).
        if (alive_[node] != 0 || lost_[node] != 0) {
            continue;
        }

        // 부분 트리의 꼭대기만 기록한다(루트는 늘 꼭대기다).
        const uint32 outer = table_[node].outer;
        if (outer != 0 && alive_[outer - 1] == 0) {
            continue;
        }

        if (table_[node].kind == GraphNodeKindDeclaredSubobject) {
            Log::Error(LogPrefabCollect,
                       "Prefab collect node {Node} is a removed declared subobject", node);
            code = AssetDiagnosticCode::PrefabRemoveNotAllowed;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!out_.removed.TryPushBack(static_cast<uint32>(node + 1))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> Collector::CheckRooted(AssetDiagnosticCode& code) noexcept {
    // 실효 루트 = 살아 있는 원형 루트 + 추가 루트(13.6.3절 — 원형 루트를 다 지우고 추가 루트만
    // 남겨도 된다).
    // 재생성이 잃은 루트도 센다(지운 것이 아니다 — 32.79절 c6b-D4).
    bool rooted = false;
    for (const uint32 root : archetype_.Roots()) {
        rooted = rooted || alive_[root] != 0 || lost_[root] != 0;
    }

    for (const PrefabAddedNode& added : out_.added) {
        rooted = rooted || (added.kind == PrefabAddedNodeKind::Object && added.parent == 0);
    }

    if (!rooted) {
        Log::Error(LogPrefabCollect, "Prefab collect instance has no live root");
        code = AssetDiagnosticCode::PrefabRemoveNotAllowed;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> Collector::CheckEntityFrame() noexcept {
    // 살아 있는 첫 원형 Actor 노드의 entityGuid가 입력 틀로 계산한 값과 같아야 한다(호출자가 틀을
    // 빠뜨리면 정규화가 조용히 어긋난다 — Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O2).
    for (usize node = 0; node < table_.Size(); ++node) {
        if (alive_[node] == 0 || !expected_[node].IsNativeA(NativeTypeKey<Actor>())) {
            continue;
        }

        auto borrowed = registry_.Resolve<Actor>(access_, input_.nodes[node]);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const Guid expected =
            PrefabInstanceEntity(input_.instanceGuid, input_.entityFrame,
                                 archetype_.NodeEntity(static_cast<uint32>(node)));
        const Guid actual = value.Value()->GetEntityGuid();
        if (actual != expected) {
            Log::Error(LogPrefabCollect,
                       "Prefab collect instance {InstanceHigh}:{InstanceLow} actor node {Node} has "
                       "entity {Actual}, not {Expected} derived from the given entity frame "
                       "(length {Length}); pass the tracked record's entityFrame",
                       input_.instanceGuid.high, input_.instanceGuid.low, node, actual, expected,
                       input_.entityFrame.Size());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<void>::Success();
    }

    return Result<void>::Success();
}

Result<void> Collector::BuildTables() noexcept {
    const Span<const PrefabNodeInfo> info = archetype_.NodeInfo();
    // 경로 머리(가장 바깥 중첩 인스턴스 Guid)도 추가 노드 NodeGuid와 겹치면 주소가 모호하다
    // (적용의 15.17절 판정과 같다).
    const Span<const PrefabArchetypePath> paths = archetype_.Paths();
    for (usize row = 1; row < paths.Size(); ++row) {
        if (auto kept = nodeGuids_.Add(paths[row].path[0]); !kept) {
            return Result<void>::Failure(kept.Error());
        }
    }

    for (usize node = 0; node < table_.Size(); ++node) {
        const bool actor = expected_[node].IsNativeA(NativeTypeKey<Actor>());
        // 지운 Actor 노드도 넣는다(파생 ID가 남은 값은 없지만 표는 원형 전체다). 파생 ID는
        // 인스턴스와 주소 Entity로 만들고 원형 frame 값(주소 Entity)으로 되돌린다(15.27절 — 빈
        // 경로면 NodeGuid).
        if (actor) {
            const Guid entity = archetype_.NodeEntity(static_cast<uint32>(node));
            auto added = entities_.InsertOrAssign(
                PrefabInstanceEntity(input_.instanceGuid, input_.entityFrame, entity), entity);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }
        }

        // 겹침 검사는 빈 경로 노드만 본다(중첩 층 NodeGuid와 같아도 주소가 갈린다 — 15.17절).
        if (archetype_.NodePaths()[node] == 0) {
            if (auto kept = nodeGuids_.Add(info[node].node); !kept) {
                return Result<void>::Failure(kept.Error());
            }
        }

        if (alive_[node] == 0) {
            // 지운 원형 노드 아래 객체는 추가 노드로 모으지 않는다(정리 전 같은 프레임).
            if (!input_.nodes[node].IsNull()) {
                if (!excluded_.Add(input_.nodes[node]) ||
                    !removedArchetype_.Add(input_.nodes[node])) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            continue;
        }

        // 같은 handle이 두 노드 자리에 오면 참조 번호를 정할 수 없다.
        if (numbers_.Contains(input_.nodes[node])) {
            Log::Error(LogPrefabCollect, "Prefab collect node {Node} repeats another node handle",
                       node);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto numbered = numbers_.InsertOrAssign(input_.nodes[node], static_cast<uint32>(node + 1));
        if (!numbered) {
            return Result<void>::Failure(numbered.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> Collector::FindTopRoots() noexcept {
    // 최상위 root: 원형 Actor 노드의 원형 root component(본문 Record → 노드 기준 Record의
    // rootComponent) 중 원형 attachParent가 null인 것(spawn 13.6.1절이 값 항목 전 staged로 고정하는
    // 집합과 같다 — 원형 기준, P4-D10). 인스턴스에서 부착·root를 바꿔도 판정은 그대로다. 최상위
    // root를 인스턴스 노드에 붙인 변경과 root를 다른 객체로 바꾼 변경은 진단한다(최상위 root 배치
    // override는 PF5 앵커).
    for (usize node = 0; node < table_.Size(); ++node) {
        if (alive_[node] == 0 || !expected_[node].IsNativeA(NativeTypeKey<Actor>())) {
            continue;
        }

        uint32 rootNumber = 0;
        if (auto read = ArchetypeReference(node, rootComponentField_, rootNumber); !read) {
            return read;
        }

        if (rootNumber > table_.Size()) {
            Log::Error(LogPrefabCollect,
                       "Prefab collect archetype node {Node} has a root component number out of "
                       "range",
                       node);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        auto actor = registry_.Resolve<Actor>(access_, input_.nodes[node]);
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto value = actor.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const ObjectHandle root = rootNumber == 0 || alive_[rootNumber - 1] == 0
                                      ? ObjectHandle{}
                                      : input_.nodes[rootNumber - 1];
        if (!(value.Value()->RootComponent() == root)) {
            // root를 바꾼 변경(원형 밖·다른 노드·추가 Component)은 기록하지 않는다.
            if (auto reported = AddBodyIssue(node); !reported) {
                return reported;
            }
        }

        if (root.IsNull()) {
            continue;
        }

        bool null = false;
        uint32 parentNumber = 0;
        if (auto judged = ArchetypeReference(rootNumber - 1, attachParentField_, parentNumber);
            !judged) {
            return judged;
        }

        null = parentNumber == 0;
        auto parent = InstanceParent(root);
        if (!parent) {
            return Result<void>::Failure(parent.Error());
        }

        if (!null) {
            // 원형에서 붙어 있던 root를 인스턴스에서 뗐는데 앵커가 없으면 그 relative는 prefab
            // 공간 값이 아니다(월드 값 — 다시 spawn하면 편입이 부모 없는 root로 보고 인스턴스
            // 원점을 한 번 더 곱한다). 부착·Transform을 기록하지 않고 진단한다(PF5d3 — 14.6절,
            // 편집기가 뗄 때 인스턴스 앵커를 두면 기록한다).
            if (parent.Value().IsNull() && !world_.GetComponentAnchor(root)) {
                if (auto added = detachedRoots_.Add(root); !added) {
                    return Result<void>::Failure(added.Error());
                }

                if (auto reported = AddBodyIssue(rootNumber - 1); !reported) {
                    return reported;
                }
            } else if (parent.Value().IsNull()) {
                if (auto checked = CheckAnchorFrame(root, rootNumber - 1); !checked) {
                    return checked;
                }
            }

            continue;
        }

        if (auto added = topRoots_.Add(root); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto checked = CheckAnchorFrame(root, rootNumber - 1); !checked) {
            return checked;
        }

        if (!parent.Value().IsNull() && numbers_.Contains(parent.Value())) {
            if (auto reported = AddBodyIssue(rootNumber - 1); !reported) {
                return reported;
            }
        }
    }

    // 조용히 넘기지 않는다: 값은 기록하되(앵커 공간 relative) 경로 frame과 다른 frame은 다시
    // spawn한 자리를 바꾼다.
    if (frameMismatches_ != 0) {
        const Guid first = archetype_.NodeInfo()[firstFrameMismatch_].node;
        Log::Warning(LogPrefabCollect,
                     "Prefab collect: {Count} anchored roots have an anchor frame that differs "
                     "from their nested path frame (first node {NodeHigh}:{NodeLow}); a respawn "
                     "places them elsewhere. Set the frame with MakePrefabPathAnchorFrame",
                     frameMismatches_, first.high, first.low);
    }

    return Result<void>::Success();
}

Result<void> Collector::CheckAnchorFrame(ObjectHandle root, usize node) noexcept {
    auto frame = world_.GetComponentAnchorFrame(root);
    if (!frame) {
        if (frame.Error() == ErrorCode::NotFound) {
            return Result<void>::Success();
        }

        return Result<void>::Failure(frame.Error());
    }

    // 원형은 해석·spawn이 같은 frame을 만들었다 — 만들 수 없으면 그 오류다.
    auto expected = MakePrefabPathAnchorFrame(archetype_, archetype_.NodePaths()[node]);
    if (!expected) {
        return Result<void>::Failure(expected.Error());
    }

    // 같은 함수·같은 입력이면 같은 비트다(정확히 비교한다).
    bool same = frame.Value().identity == expected.Value().identity;
    for (usize index = 0; same && index < 16; ++index) {
        same = frame.Value().matrix.m[index] == expected.Value().matrix.m[index];
    }

    if (!same) {
        if (frameMismatches_ == 0) {
            firstFrameMismatch_ = node;
        }

        ++frameMismatches_;
    }

    return Result<void>::Success();
}

Result<ObjectHandle> Collector::InstanceParent(ObjectHandle root) noexcept {
    auto scene = registry_.Resolve<SceneComponent>(access_, root);
    if (!scene) {
        return Result<ObjectHandle>::Failure(scene.Error());
    }

    auto component = scene.Value().Get();
    if (!component) {
        return Result<ObjectHandle>::Failure(component.Error());
    }

    return Result<ObjectHandle>::Success(component.Value()->Parent());
}

Result<bool> Collector::IsLive(ObjectHandle handle, const TypeLease& lease) noexcept {
    // World 파괴 요청(프레임 끝 정리 전)도 지운 객체다(CheckNodes와 같은 판정).
    if (lease.IsNativeA(NativeTypeKey<Actor>())) {
        auto state = world_.GetActorState(handle);
        if (!state) {
            return Result<bool>::Failure(state.Error());
        }

        return Result<bool>::Success(state.Value() != ActorState::PendingDestroy);
    }

    if (lease.IsNativeA(NativeTypeKey<Component>())) {
        auto state = world_.GetComponentState(handle);
        if (!state) {
            return Result<bool>::Failure(state.Error());
        }

        return Result<bool>::Success(state.Value() != ComponentState::PendingDestroy);
    }

    return Result<bool>::Success(true);
}

Result<void> Collector::EmitNestedInstances() noexcept {
    const PrefabOverrideSet* spawned = input_.spawned;
    if (spawned == nullptr) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < spawned->added.Size(); ++index) {
        const PrefabAddedNode& node = spawned->added[index];
        if (node.kind != PrefabAddedNodeKind::NestedInstance) {
            continue;
        }

        // G는 층 원형 경로 머리라 nodeGuids_에 이미 있다 — 다른 추가 노드가 쓰지 못하게 그대로
        // 둔다. 흡수한 층은 항목을 내지 않는다(층 노드 주소는 다음 기준 원형의 중첩 노드다).
        const Guid& layer = spawned->addresses[spawned->archetypeNodes + index].node;
        bool absorbed = false;
        for (const Guid& candidate : input_.absorbedNested) {
            absorbed = absorbed || candidate == layer;
        }

        if (absorbed) {
            continue;
        }

        PrefabNodeAddress address(allocator_);
        address.node = layer;
        PrefabAddedNode copy(allocator_);
        copy.kind = PrefabAddedNodeKind::NestedInstance;
        copy.transform = node.transform;
        if (!copy.prefab.TryAssign(node.prefab) || !nodeGuids_.Add(address.node) ||
            !out_.addresses.TryPushBack(Move(address)) || !out_.added.TryPushBack(Move(copy)) ||
            !addedHandles_.TryPushBack(ObjectHandle{}) || !addedLeases_.TryEmplaceBack()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> Collector::CollectAdded(AssetDiagnosticCode& code) noexcept {
    // 1. spawn 대응(주소 순 — 앞 수집 순서 그대로라 왕복이 같은 주소다).
    for (const PrefabSpawnedNode& entry : input_.added) {
        if (entry.handle.IsNull()) {
            continue;
        }

        if (entry.handle.registry != registry_.HandleDomain()) {
            Log::Error(LogPrefabCollect, "Prefab collect added node belongs to another registry");
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        auto borrowed = registry_.Resolve<Object>(access_, entry.handle);
        if (!borrowed) {
            if (borrowed.Error() == ErrorCode::StaleHandle ||
                borrowed.Error() == ErrorCode::Destroyed) {
                continue;
            }

            return Result<void>::Failure(borrowed.Error());
        }

        auto outer = registry_.GetOuter(access_, entry.handle);
        if (!outer) {
            return Result<void>::Failure(outer.Error());
        }

        if (excluded_.Contains(outer.Value())) {
            if (auto kept = excluded_.Add(entry.handle); !kept) {
                return Result<void>::Failure(kept.Error());
            }

            continue;
        }

        auto lease = registry_.AcquireType(access_, entry.handle);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto live = IsLive(entry.handle, lease.Value());
        if (!live) {
            return Result<void>::Failure(live.Error());
        }

        auto unsaveable = IsUnsaveableObject(registry_, access_, entry.handle, lease.Value());
        if (!unsaveable) {
            return Result<void>::Failure(unsaveable.Error());
        }

        // 앞 수집 뒤 클래스가 저장 불가가 됐으면 2단계와 같이 뺀다(Runtime 출처도 — 14.4절).
        if (!live.Value() || unsaveable.Value()) {
            if (auto kept = excluded_.Add(entry.handle); !kept) {
                return Result<void>::Failure(kept.Error());
            }

            continue;
        }

        if (numbers_.Contains(entry.handle)) {
            Log::Error(LogPrefabCollect, "Prefab collect added node repeats another node handle");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // spawn 대응은 InstanceAdded·선언 subobject다 — 원형 노드 출처는 다른 인스턴스의 노드다
        // (14.4절).
        if (auto foreign = RejectForeignPrefabNode(entry.handle); !foreign) {
            return foreign;
        }

        if (auto added = AddNode(entry.handle, entry.node, code); !added) {
            return added;
        }
    }

    // 2. 원형 Actor 노드·대응 Actor 노드·추가 루트 아래 새 객체(DepthFirst — Outer가 앞).
    Array<ObjectHandle> roots(allocator_);
    for (usize node = 0; node < table_.Size(); ++node) {
        if (alive_[node] != 0 && expected_[node].IsNativeA(NativeTypeKey<Actor>()) &&
            !roots.TryPushBack(input_.nodes[node])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // NestedInstance 자리(EmitNestedInstances)는 handle이 null이다.
    for (usize index = 0; index < addedHandles_.Size(); ++index) {
        if (!addedHandles_[index].IsNull() &&
            addedLeases_[index].IsNativeA(NativeTypeKey<Actor>()) &&
            !roots.TryPushBack(addedHandles_[index])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const usize fixedRoots = roots.Size();
    if (!roots.TryAppend(input_.addedRoots)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<ObjectHandle> inners(allocator_);
    for (usize index = 0; index < roots.Size(); ++index) {
        const ObjectHandle root = roots[index];
        if (index >= fixedRoots) {
            // 추가 루트: 원형 노드·Actor 아닌 객체는 호출 오류, 이미 모은 것은 건너뛴다.
            if (root.IsNull() || root.registry != registry_.HandleDomain()) {
                Log::Error(LogPrefabCollect,
                           "Prefab collect added root is null or belongs to another registry");
                return Result<void>::Failure(root.IsNull() ? ErrorCode::InvalidArgument
                                                           : ErrorCode::WrongContext);
            }

            const uint32* number = numbers_.Find(root);
            if ((number != nullptr && *number <= out_.archetypeNodes) ||
                removedArchetype_.Contains(root)) {
                Log::Error(LogPrefabCollect, "Prefab collect added root is an archetype node");
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (number != nullptr) {
                // 이미 모은 추가 노드(대응·앞 루트)다 — Actor여야 한다.
                if (!addedLeases_[*number - out_.archetypeNodes - 1].IsNativeA(
                        NativeTypeKey<Actor>())) {
                    Log::Error(LogPrefabCollect, "Prefab collect added root is not an actor");
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                continue;
            }

            if (excluded_.Contains(root)) {
                continue;
            }

            auto lease = registry_.AcquireType(access_, root);
            if (!lease) {
                // 회수된 루트는 지운 추가 노드다(대응 항목과 같다).
                if (lease.Error() == ErrorCode::StaleHandle ||
                    lease.Error() == ErrorCode::Destroyed) {
                    continue;
                }

                return Result<void>::Failure(lease.Error());
            }

            if (!lease.Value().IsNativeA(NativeTypeKey<Actor>())) {
                Log::Error(LogPrefabCollect, "Prefab collect added root is not an actor");
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto live = IsLive(root, lease.Value());
            if (!live) {
                return Result<void>::Failure(live.Error());
            }

            if (!live.Value()) {
                continue;
            }

            // 저장 불가 클래스·Runtime 출처 루트는 부분 트리째 뺀다(14.4절).
            auto unsaveable = IsUnsaveableObject(registry_, access_, root, lease.Value());
            if (!unsaveable) {
                return Result<void>::Failure(unsaveable.Error());
            }

            if (unsaveable.Value()) {
                if (auto kept = excluded_.Add(root); !kept) {
                    return Result<void>::Failure(kept.Error());
                }

                continue;
            }

            // 이 인스턴스 표에 없는 원형 노드 출처는 다른 인스턴스의 노드다(14.4절).
            if (auto foreign = RejectForeignPrefabNode(root); !foreign) {
                return foreign;
            }

            if (auto added = AddNode(root, Guid{}, code); !added) {
                return added;
            }
        }

        inners.Clear();
        if (auto collected = registry_.CollectInners(access_, root, InnerOrder::DepthFirst, inners);
            !collected) {
            return collected;
        }

        for (const ObjectHandle inner : inners) {
            if (numbers_.Contains(inner) || excluded_.Contains(inner)) {
                continue;
            }

            auto outer = registry_.GetOuter(access_, inner);
            if (!outer) {
                return Result<void>::Failure(outer.Error());
            }

            const uint32* outerNumber = numbers_.Find(outer.Value());
            auto lease = registry_.AcquireType(access_, inner);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            auto origin = registry_.GetOrigin(access_, inner);
            if (!origin) {
                return Result<void>::Failure(origin.Error());
            }

            auto live = IsLive(inner, lease.Value());
            if (!live) {
                return Result<void>::Failure(live.Error());
            }

            auto unsaveable = IsUnsaveableObject(registry_, access_, inner, lease.Value());
            if (!unsaveable) {
                return Result<void>::Failure(unsaveable.Error());
            }

            // 모으지 않는 객체: Outer를 뺐거나 표 밖, 원형 노드 아래 선언 subobject(클래스에 뒤에
            // 더한 것 — graph 2a가 다시 만든다), 저장 불가 클래스·Runtime 출처(14.4절), 파괴 요청.
            // 자손도 뺀다.
            const bool skip = outerNumber == nullptr ||
                              (origin.Value() == ObjectOrigin::ClassSubobject &&
                               *outerNumber <= out_.archetypeNodes) ||
                              unsaveable.Value() || !live.Value();
            if (skip) {
                if (auto kept = excluded_.Add(inner); !kept) {
                    return Result<void>::Failure(kept.Error());
                }

                continue;
            }

            // 이 인스턴스 표에 없는 원형 노드 출처는 다른 인스턴스의 노드다(14.4절).
            if (origin.Value() == ObjectOrigin::PrefabNode) {
                Log::Error(LogPrefabCollect, "Prefab collect found a prefab node of another "
                                             "instance under this instance");
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto added = AddNode(inner, Guid{}, code); !added) {
                return added;
            }
        }
    }

    // 추가 루트 Actor의 root component(Record가 배치 필드를 뺀다 — spawn이 거부한다).
    for (usize index = 0; index < out_.added.Size(); ++index) {
        if (out_.added[index].kind != PrefabAddedNodeKind::Object ||
            out_.added[index].parent != 0) {
            continue;
        }

        auto actor = registry_.Resolve<Actor>(access_, addedHandles_[index]);
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto value = actor.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const ObjectHandle root = value.Value()->RootComponent();
        if (root.IsNull()) {
            continue;
        }

        if (auto kept = addedRootComponents_.Add(root); !kept) {
            return Result<void>::Failure(kept.Error());
        }

        // 추가 루트를 인스턴스 노드에 붙인 배치는 기록하지 않는다(PF5 앵커) — 진단한다.
        auto scene = registry_.Resolve<SceneComponent>(access_, root);
        if (!scene) {
            return Result<void>::Failure(scene.Error());
        }

        auto component = scene.Value().Get();
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        const ObjectHandle parent = component.Value()->Parent();
        if (!parent.IsNull() && numbers_.Contains(parent)) {
            if (auto reported =
                    AddAddedIssue(index, AssetDiagnosticCode::PrefabOverridePathInvalid);
                !reported) {
                return reported;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> Collector::RejectForeignPrefabNode(ObjectHandle handle) noexcept {
    auto origin = registry_.GetOrigin(access_, handle);
    if (!origin) {
        return Result<void>::Failure(origin.Error());
    }

    if (origin.Value() != ObjectOrigin::PrefabNode) {
        return Result<void>::Success();
    }

    Log::Error(LogPrefabCollect,
               "Prefab collect added node or root is a prefab node of another instance");
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> Collector::AddNode(ObjectHandle handle, Guid node,
                                AssetDiagnosticCode& code) noexcept {
    auto lease = registry_.AcquireType(access_, handle);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto outer = registry_.GetOuter(access_, handle);
    if (!outer) {
        return Result<void>::Failure(outer.Error());
    }

    auto origin = registry_.GetOrigin(access_, handle);
    if (!origin) {
        return Result<void>::Failure(origin.Error());
    }

    const TypeSchema& schema = lease.Value().Schema();
    const uint32* outerNumber = numbers_.Find(outer.Value());
    const bool actor = lease.Value().IsNativeA(NativeTypeKey<Actor>());
    const usize index = out_.added.Size();
    PrefabAddedNode added(allocator_);
    added.schemaVersion = schema.version;
    if (origin.Value() == ObjectOrigin::ClassSubobject && outerNumber != nullptr &&
        *outerNumber > out_.archetypeNodes) {
        // 추가 노드의 선언 subobject: 소유 타입 표에서 이름 = 소유 필드 도구 이름인 항목이다(graph
        // 저장과 같은 판정).
        if (out_.added[*outerNumber - out_.archetypeNodes - 1].kind ==
            PrefabAddedNodeKind::DeclaredSubobject) {
            Log::Error(LogPrefabCollect,
                       "Prefab collect added node {Index} is a class subobject of an added class "
                       "subobject, which override sets cannot hold yet",
                       index);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        added.kind = PrefabAddedNodeKind::DeclaredSubobject;
        added.parent = *outerNumber;
        String name(allocator_);
        if (auto named = registry_.GetName(access_, handle, name); !named) {
            return named;
        }

        const TypeSchema& owner = addedLeases_[*outerNumber - out_.archetypeNodes - 1].Schema();
        for (const SubobjectSchema& entry : owner.subobjects) {
            const FieldSchema* field = FindField(owner, entry.id);
            const Span<const char> effective =
                field == nullptr ? Span<const char>()
                                 : (field->toolName.IsEmpty() ? field->name : field->toolName);
            if (field != nullptr && StringView(effective.Data(), effective.Size()) == name.View()) {
                added.subobject = entry.id;
                break;
            }
        }

        if (added.subobject == Guid{}) {
            Log::Error(LogPrefabCollect,
                       "Prefab collect added node {Index} is a class subobject missing from its "
                       "owner type",
                       index);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (node == Guid{}) {
            node = PrefabSubobjectNodeGuid(out_.addresses[*outerNumber - 1].node, added.subobject);
        }
    } else {
        // 추가 루트는 Actor(부모 0·이름 None), 부모가 있는 노드는 Actor가 아니고 이름이 있다
        // (13.6.3절 모양 — 어기면 옮긴 노드).
        if ((outerNumber == nullptr) != actor) {
            Log::Error(LogPrefabCollect,
                       "Prefab collect added node {Index} has an invalid shape: a top-level added "
                       "node must be an actor and a parented one a non-actor",
                       index);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        added.type = schema.id;
        if (outerNumber != nullptr) {
            added.parent = *outerNumber;
            String name(allocator_);
            if (auto named = registry_.GetName(access_, handle, name); !named) {
                return named;
            }

            // 부모 있는 추가 노드는 이름으로 묶인다(spawn이 빈 이름을 거부한다 — 13.6.3절).
            if (name.IsEmpty()) {
                Log::Error(LogPrefabCollect,
                           "Prefab collect added node {Index} has an empty name under its outer",
                           index);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            NamePool* names = registry_.Names();
            if (names == nullptr) {
                platform::Fatal("Prefab collect: world without a name pool has a named node");
            }

            auto token = names->TryIntern(name.View());
            if (!token) {
                return Result<void>::Failure(token.Error());
            }

            added.name = token.Value();
        }

        if (node == Guid{} && input_.guids.nodeGuid != nullptr) {
            auto asked = input_.guids.nodeGuid(handle, input_.guids.user);
            if (!asked) {
                return Result<void>::Failure(asked.Error());
            }

            node = asked.Value();
        }
    }

    if (node == Guid{}) {
        Log::Error(LogPrefabCollect, "Prefab collect added node {Index} has no node guid", index);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (nodeGuids_.Contains(node)) {
        Log::Error(LogPrefabCollect,
                   "Prefab collect added node {Index} repeats node guid {Node} of another node",
                   index, node);
        code = AssetDiagnosticCode::PrefabDuplicateNodeGuid;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 추가 Actor를 가리키는 SoftEntityId: 지금 entityGuid(새로 더한 Actor)와 파생 ID(spawn이 만든
    // 추가 Actor) 모두 NodeGuid로 되돌린다.
    if (actor) {
        auto borrowed = registry_.Resolve<Actor>(access_, handle);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        // 빈 entityGuid는 넣지 않는다(빈 SoftEntityId가 이 Actor를 가리키게 된다).
        const Guid entity = value.Value()->GetEntityGuid();
        if ((!(entity == Guid{}) && !entities_.InsertOrAssign(entity, node)) ||
            !entities_.InsertOrAssign(
                PrefabInstanceEntity(input_.instanceGuid, input_.entityFrame, node), node)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    PrefabNodeAddress address(allocator_);
    address.node = node;
    if (!nodeGuids_.Add(node) || !out_.addresses.TryPushBack(Move(address)) ||
        !out_.added.TryPushBack(Move(added)) || !addedHandles_.TryPushBack(handle) ||
        !addedLeases_.TryPushBack(Move(lease.Value())) ||
        !numbers_.InsertOrAssign(handle, static_cast<uint32>(out_.addresses.Size()))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> Collector::CollectAddedRecord(usize index, AssetDiagnosticCode& code) noexcept {
    const ObjectHandle handle = addedHandles_[index];
    const TypeLease& lease = addedLeases_[index];
    const TypeSchema& schema = lease.Schema();
    Guid skipped[MaxSkippedFields];
    usize skippedCount = 0;
    if (!(schema.subobjectListField == Guid{})) {
        skipped[skippedCount++] = schema.subobjectListField;
    }

    if (lease.IsNativeA(NativeTypeKey<Actor>())) {
        skipped[skippedCount++] = entityGuidField_;
    }

    // 추가 루트 부착은 spawn이 정한다(P4-D10). relativeTransform은 앵커 있는 root만 prefab 공간
    // 값이라 기록한다(PF5d3 — 앵커 없는 값은 월드·구운 값, Docs/Design/Prefab 14.6절).
    if (addedRootComponents_.Contains(handle)) {
        if (!world_.GetComponentAnchor(handle)) {
            skipped[skippedCount++] = relativeTransformField_;
        }

        skipped[skippedCount++] = attachParentField_;
    }

    ObjectRecordReferences references;
    references.number = &Collector::Number;
    references.user = this;
    ObjectRecordOptions options;
    options.limits = MakePrefabGraphLimits();
    // spawn이 건너뛰는 필드는 쓰지 않는다(왕복이 같은 byte — P4-D10).
    options.policy.excludedFlags = PrefabSpawnSkippedFlags;
    options.skipFields = Span<const Guid>(skipped, skippedCount);
    external_ = false;
    removedReference_ = false;
    auto encoded = EncodeObjectRecord(allocator_, registry_, access_, handle, references, options);
    if (!encoded) {
        if (external_) {
            Log::Error(LogPrefabCollect,
                       "Prefab collect added node {Index} references an object outside the "
                       "instance",
                       index);
            code = AssetDiagnosticCode::PrefabExternalReference;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<void>::Failure(encoded.Error());
    }

    if (removedReference_) {
        if (auto reported = AddAddedIssue(index, AssetDiagnosticCode::PrefabReferenceToRemovedNode);
            !reported) {
            return reported;
        }
    }

    Array<uint8>& record = encoded.Value();
    if (auto rewritten = RewriteRecordGuids(allocator_, Span<uint8>(record.Data(), record.Size()),
                                            GeneratedType<SoftEntityId>::Id(), softEntityField_,
                                            &Collector::NormalizeEntity, this);
        !rewritten) {
        return Result<void>::Failure(rewritten.Error());
    }

    out_.added[index].record = Move(record);

    // Event 바인딩은 기록하지 않는다(P4-D11 — spawn은 Event 필드를 거부한다). 바인딩이 있으면
    // 진단한다(죽은 대상 — 번호 0 — 은 다시 spawn해도 생기지 않는다).
    bool events = false;
    for (const FieldSchema& field : schema.fields) {
        events = events || IsEventField(field);
    }

    if (!events) {
        return Result<void>::Success();
    }

    // 바인딩 대상이 인스턴스 밖이어도 실패하지 않는다(있다는 것만 본다 — 진단).
    options.events = true;
    references.number = &Collector::EventNumber;
    auto withEvents =
        EncodeObjectRecord(allocator_, registry_, access_, handle, references, options);
    if (!withEvents) {
        return Result<void>::Failure(withEvents.Error());
    }

    if (auto opened = instanceIndex_.Open(withEvents.Value().View()); !opened) {
        return opened;
    }

    Array<RecordEventBinding> bindings(allocator_);
    for (const FieldSchema& field : schema.fields) {
        if (!IsEventField(field)) {
            continue;
        }

        const Guid path[] = {field.id};
        RecordUnit unit;
        bool present = false;
        if (auto found = instanceIndex_.Find(path, unit, present); !found) {
            return found;
        }

        if (!present) {
            continue;
        }

        bindings.Clear();
        if (auto read = ReadRecordEventBindings(allocator_, unit.wireType, unit.payload, bindings);
            !read) {
            return read;
        }

        bool bound = false;
        for (const RecordEventBinding& binding : bindings) {
            bound = bound || binding.target != 0;
        }

        if (bound) {
            return AddAddedIssue(index, AssetDiagnosticCode::PrefabOverridePathInvalid);
        }
    }

    return Result<void>::Success();
}

Result<void> Collector::ArchetypeReference(usize node, const Guid& field, uint32& number) noexcept {
    const Guid path[] = {field};
    RecordUnit unit;
    bool found = false;
    if (auto body = FindRecordUnit(allocator_, table_[node].record, path, unit, found); !body) {
        return body;
    }

    if (!found) {
        const GraphNodeTableEntry& entry = table_[node];
        const bool declared = entry.kind == GraphNodeKindDeclaredSubobject;
        auto baseline = AcquireNodeBaseline(
            expected_[node], declared ? &expected_[entry.outer - 1] : nullptr,
            declared ? entry.subobject : Guid{}, ClassDefaultsConfiguration::Editor, allocator_);
        if (!baseline) {
            return Result<void>::Failure(baseline.Error());
        }

        if (baseline.Value().present) {
            if (auto base = FindRecordUnit(allocator_, baseline.Value().record, path, unit, found);
                !base) {
                return base;
            }
        }
    }

    // 참조 wire는 번호(U32 little-endian)다 — 단위가 없으면 기본값 null이다.
    number = 0;
    if (!found) {
        return Result<void>::Success();
    }

    if (unit.payload.Size() != sizeof(uint32)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (usize index = 0; index < sizeof(uint32); ++index) {
        number |= static_cast<uint32>(unit.payload[index]) << (index * 8);
    }

    return Result<void>::Success();
}

Result<void> Collector::AddAddedIssue(usize index, AssetDiagnosticCode code) noexcept {
    PrefabOverrideIssue issue;
    issue.code = code;
    issue.kind = PrefabOverrideEntryKind::Added;
    issue.entry = static_cast<uint32>(index);
    issue.node = out_.addresses[out_.archetypeNodes + index].node;
    return issues_.TryPushBack(issue) ? Result<void>::Success()
                                      : Result<void>::Failure(ErrorCode::OutOfMemory);
}

Result<void> Collector::AddBodyIssue(usize node, PrefabOverrideEntryKind kind,
                                     AssetDiagnosticCode code) noexcept {
    PrefabOverrideIssue issue;
    issue.code = code;
    issue.kind = kind;
    issue.entry = PrefabOverrideBodyEntry;
    issue.node = archetype_.NodeInfo()[node].node;
    issue.path = archetype_.NodePaths()[node];
    return issues_.TryPushBack(issue) ? Result<void>::Success()
                                      : Result<void>::Failure(ErrorCode::OutOfMemory);
}

Result<uint32> Collector::Number(ObjectHandle target, bool, void* user) noexcept {
    auto& self = *static_cast<Collector*>(user);
    if (const uint32* found = self.numbers_.Find(target)) {
        return Result<uint32>::Success(*found);
    }

    // 빼낸 객체(지운 노드·모으지 않는 객체)와 파괴 요청 객체는 null로 쓰고 진단한다(그래프 저장의
    // Exclude·spawn의 지운 노드 참조와 같다 — 프레임 정리 시점에 따라 결과가 달라지지 않게).
    bool removed = self.excluded_.Contains(target);
    if (!removed && target.registry == self.registry_.HandleDomain()) {
        auto lease = self.registry_.AcquireType(self.access_, target);
        if (lease) {
            auto live = self.IsLive(target, lease.Value());
            removed = live && !live.Value();
        }
    }

    if (removed) {
        self.removedReference_ = true;
        return Result<uint32>::Success(0);
    }

    self.external_ = true;
    return Result<uint32>::Failure(ErrorCode::InvalidArgument);
}

Result<uint32> Collector::EventNumber(ObjectHandle target, bool, void* user) noexcept {
    const auto& self = *static_cast<const Collector*>(user);
    const uint32* found = self.numbers_.Find(target);
    return Result<uint32>::Success(found != nullptr ? *found : ExternalBindingNumber);
}

Result<Guid> Collector::NormalizeEntity(Guid value, void* user) noexcept {
    const auto& self = *static_cast<const Collector*>(user);
    const Guid* found = self.entities_.Find(value);
    return Result<Guid>::Success(found != nullptr ? *found : value);
}

Result<Guid> Collector::ClearRemovedEntity(Guid value, void* user) noexcept {
    const auto& self = *static_cast<const Collector*>(user);
    return Result<Guid>::Success(self.removedActors_.Contains(value) ? Guid{} : value);
}

Result<void> Collector::CollectNode(usize node, AssetDiagnosticCode& code) noexcept {
    const ObjectHandle handle = input_.nodes[node];
    const TypeLease& lease = expected_[node];
    const TypeSchema& schema = lease.Schema();
    node_ = node;
    schema_ = &schema;
    skippedCount_ = 0;
    fieldCursor_ = 0;
    recorded_ = false;
    if (!(schema.subobjectListField == Guid{})) {
        skipped_[skippedCount_++] = schema.subobjectListField;
    }

    if (lease.IsNativeA(NativeTypeKey<Actor>())) {
        skipped_[skippedCount_++] = entityGuidField_;
    }

    // 최상위 root 부착은 spawn이 정한다(P4-D10). relativeTransform은 앵커 있는 root만 원형 값과
    // 비교한다(PF5d3 — 구운 root는 인스턴스 Transform을 품는다, Docs/Design/Prefab 14.6절).
    if (topRoots_.Contains(handle)) {
        if (!world_.GetComponentAnchor(handle)) {
            skipped_[skippedCount_++] = relativeTransformField_;
        }

        skipped_[skippedCount_++] = attachParentField_;
    } else if (detachedRoots_.Contains(handle)) {
        skipped_[skippedCount_++] = relativeTransformField_;
        skipped_[skippedCount_++] = attachParentField_;
    }

    ObjectRecordReferences references;
    references.number = &Collector::Number;
    references.user = this;
    ObjectRecordOptions options;
    options.limits = MakePrefabGraphLimits();
    options.skipFields = Span<const Guid>(skipped_, skippedCount_);
    options.events = true;
    external_ = false;
    removedReference_ = false;
    auto encoded = EncodeObjectRecord(allocator_, registry_, access_, handle, references, options);
    if (!encoded) {
        if (external_) {
            Log::Error(LogPrefabCollect,
                       "Prefab collect node {Node} references an object outside the instance",
                       node);
            code = AssetDiagnosticCode::PrefabExternalReference;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<void>::Failure(encoded.Error());
    }

    if (removedReference_) {
        if (auto reported = AddBodyIssue(node, PrefabOverrideEntryKind::Value,
                                         AssetDiagnosticCode::PrefabReferenceToRemovedNode);
            !reported) {
            return reported;
        }
    }

    Array<uint8>& record = encoded.Value();
    if (auto rewritten = RewriteRecordGuids(allocator_, Span<uint8>(record.Data(), record.Size()),
                                            GeneratedType<SoftEntityId>::Id(), softEntityField_,
                                            &Collector::NormalizeEntity, this);
        !rewritten) {
        return Result<void>::Failure(rewritten.Error());
    }

    const GraphNodeTableEntry& entry = table_[node];
    const bool declared = entry.kind == GraphNodeKindDeclaredSubobject;
    auto baseline = AcquireNodeBaseline(lease, declared ? &expected_[entry.outer - 1] : nullptr,
                                        declared ? entry.subobject : Guid{},
                                        ClassDefaultsConfiguration::Editor, allocator_);
    if (!baseline) {
        return Result<void>::Failure(baseline.Error());
    }

    if (auto opened = instanceIndex_.Open(record.View()); !opened) {
        return opened;
    }

    if (auto opened = bodyIndex_.Open(entry.record); !opened) {
        return opened;
    }

    if (auto opened = baseIndex_.Open(baseline.Value().present ? baseline.Value().record
                                                               : Span<const uint8>());
        !opened) {
        return opened;
    }

    explicitUnits_ = nullptr;
    explicitKeys_ = {};
    if (input_.explicitOverrides != nullptr) {
        // 주소로 찾는다(같은 prefab 두 사본은 경로가 달라 따로다 — 15.27절 PF6d3).
        const PrefabNodeRef address(archetype_.Paths()[archetype_.NodePaths()[node]].path.View(),
                                    archetype_.NodeInfo()[node].node);
        explicitUnits_ = input_.explicitOverrides->Units(address);
        explicitKeys_ = input_.explicitOverrides->Keys(address);
    }

    const usize explicitCount = explicitUnits_ != nullptr ? explicitUnits_->Count() : 0;
    if (auto sized = explicitUsed_.TryResize(explicitCount); !sized) {
        return sized;
    }

    for (uint8& used : explicitUsed_) {
        used = 0;
    }

    valuesStart_ = out_.values.Size();
    keysStart_ = out_.keys.Size();
    if (auto compared = ForEachOverrideUnit(lease, &Collector::VisitUnit, this); !compared) {
        return compared;
    }

    if (auto explicitEntries = CollectExplicit(); !explicitEntries) {
        return explicitEntries;
    }

    if (auto events = CompareEvents(); !events) {
        return events;
    }

    return recorded_ ? AddTypeVersion(schema) : Result<void>::Success();
}

Result<void> Collector::VisitUnit(Span<const Guid> unit, void* user) noexcept {
    return static_cast<Collector*>(user)->CompareUnit(unit);
}

Result<void> Collector::ArchetypeUnit(Span<const Guid> path, RecordUnit& unit,
                                      bool& found) noexcept {
    if (auto body = bodyIndex_.Find(path, unit, found); !body || found) {
        return body;
    }

    return baseIndex_.Find(path, unit, found);
}

Result<void> Collector::CompareUnit(Span<const Guid> unit) noexcept {
    // 단위는 스키마 필드 순서로 온다 — 최상위 필드를 앞으로만 찾는다.
    const Span<const FieldSchema> fields = schema_->fields;
    while (fieldCursor_ < fields.Size() && !(fields[fieldCursor_].id == unit[0])) {
        ++fieldCursor_;
    }

    if (fieldCursor_ == fields.Size()) {
        platform::Fatal("Prefab collect: override unit outside the schema field order");
    }

    const FieldSchema& field = fields[fieldCursor_];
    if ((field.flags & PrefabSpawnSkippedFlags) != 0) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < skippedCount_; ++index) {
        if (skipped_[index] == unit[0]) {
            return Result<void>::Success();
        }
    }

    RecordUnit instance;
    bool present = false;
    if (auto found = instanceIndex_.Find(unit, instance, present); !found) {
        return found;
    }

    // 전부 저장 Record라 단위가 늘 있다 — 없으면 기록할 값이 없다.
    if (!present) {
        return Result<void>::Success();
    }

    RecordUnit archetype;
    bool known = false;
    if (auto found = ArchetypeUnit(unit, archetype, known); !found) {
        return found;
    }

    // 명시 단위는 원형과 같아도 기록한다(13.8.1절 — key 단위 필드는 명시 key로만).
    const bool keyed = unit.Size() == 1 && IsPrefabKeyField(field);
    const bool forced = !keyed && explicitUnits_ != nullptr && MarkExplicit(unit);
    // 원형은 저장된 본문이라 배열이 묶음일 수 있고 인스턴스는 늘 태그형이다.
    auto same = known ? SameWireValue(allocator_, archetype.wireType, archetype.payload,
                                      instance.wireType, instance.payload)
                      : Result<bool>::Success(false);
    if (!same) {
        return Result<void>::Failure(same.Error());
    }

    if (same.Value()) {
        return forced ? AddValue(unit, instance) : Result<void>::Success();
    }

    if (known && archetype.wireType == instance.wireType) {
        auto cleared = RemovedTargetCleared(unit, field, archetype, instance);
        if (!cleared) {
            return Result<void>::Failure(cleared.Error());
        }

        if (cleared.Value()) {
            return forced ? AddValue(unit, instance) : Result<void>::Success();
        }
    }

    if (keyed && (!known || archetype.wireType == instance.wireType)) {
        return CompareKeys(unit, field, instance, known ? &archetype : nullptr);
    }

    return AddValue(unit, instance);
}

Result<bool> Collector::RemovedTargetCleared(Span<const Guid> unit, const FieldSchema& top,
                                             const RecordUnit& archetype,
                                             const RecordUnit& instance) noexcept {
    // SoftEntityId 멤버(entity — wire Guid): 원형 값이 지운 Actor 노드의 NodeGuid이고 인스턴스가
    // 빈 Guid면 같다(spawn·되돌리기가 지운 Actor를 빈 값으로 쓴다).
    if (unit.Size() > 1 && unit[unit.Size() - 1] == softEntityField_ &&
        archetype.wireType == static_cast<uint32>(WireType::Guid)) {
        if (removedActors_.IsEmpty() || instance.payload.Size() != sizeof(Guid) ||
            !AllZero(instance.payload)) {
            return Result<bool>::Success(false);
        }

        auto reader = ArchiveReader::Create(archetype.payload);
        if (!reader) {
            return Result<bool>::Failure(reader.Error());
        }

        auto guid = reader.Value().ReadGuid();
        if (!guid) {
            return Result<bool>::Failure(guid.Error());
        }

        return Result<bool>::Success(removedActors_.Contains(guid.Value()));
    }

    if (archetype.wireType != static_cast<uint32>(WireType::U32)) {
        // 배열·Map·InstancedStruct 통째 값은 안의 SoftEntityId를 같은 규칙으로 비운 뒤 견준다.
        if (removedActors_.IsEmpty()) {
            return Result<bool>::Success(false);
        }

        Array<uint8> cleared(allocator_);
        if (auto copied = cleared.TryAppend(archetype.payload); !copied) {
            return Result<bool>::Failure(copied.Error());
        }

        auto changed = RewriteWireValueGuids(allocator_, archetype.wireType,
                                             Span<uint8>(cleared.Data(), cleared.Size()),
                                             GeneratedType<SoftEntityId>::Id(), softEntityField_,
                                             &Collector::ClearRemovedEntity, this);
        if (!changed) {
            return Result<bool>::Failure(changed.Error());
        }

        if (changed.Value() == 0) {
            return Result<bool>::Success(false);
        }

        return SameWireValue(allocator_, archetype.wireType, cleared.View(), instance.wireType,
                             instance.payload);
    }

    // 단위 끝 필드(struct 멤버 단계는 그 struct 타입 표)가 단일 참조인지 본다.
    const FieldSchema* leaf = &top;
    TypeLease holder;
    for (usize step = 1; step < unit.Size(); ++step) {
        if (leaf->value.kind != ValueKind::Struct) {
            return Result<bool>::Success(false);
        }

        auto lease = registry_.AcquireRegisteredType(access_, leaf->value.type);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        holder = Move(lease.Value());
        leaf = FindField(holder.Schema(), unit[step]);
        if (leaf == nullptr) {
            return Result<bool>::Success(false);
        }
    }

    const bool reference = leaf->kind == FieldKind::ObjectReference ||
                           leaf->value.kind == ValueKind::ObjectReference ||
                           leaf->value.kind == ValueKind::WeakObjectReference;
    if (!reference) {
        return Result<bool>::Success(false);
    }

    auto before = prefab_editor_detail::ReadReferenceNumber(archetype.payload);
    auto now = prefab_editor_detail::ReadReferenceNumber(instance.payload);
    if (!before || !now || now.Value() != 0 || before.Value() == 0 ||
        before.Value() > table_.Size()) {
        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(alive_[before.Value() - 1] == 0);
}

Result<void> Collector::CompareKeys(Span<const Guid> unit, const FieldSchema& field,
                                    const RecordUnit& instance,
                                    const RecordUnit* archetype) noexcept {
    KeyedEntries now(allocator_);
    if (auto read = ReadKeyedEntries(instance.wireType, instance.payload, now); !read) {
        return read;
    }

    KeyedEntries before(allocator_);
    if (archetype != nullptr) {
        if (auto read = ReadKeyedEntries(archetype->wireType, archetype->payload, before); !read) {
            return read;
        }
    }

    // key byte 순으로 맞춰 걷는다(key는 필드 안에서 유일하다).
    auto byKey = [](const KeyedEntry& left, const KeyedEntry& right) noexcept {
        return prefab_editor_detail::OverrideBytesLess(left.key, right.key);
    };
    now.entries.Sort(byKey);
    before.entries.Sort(byKey);
    const bool set = field.value.kind == ValueKind::Set;
    const uint32 keyKind = static_cast<uint32>(set ? field.element.kind : field.key.kind);
    const uint32 valueWire = set ? 0u : now.valueWire;
    usize left = 0;
    usize right = 0;
    while (left < now.entries.Size() || right < before.entries.Size()) {
        const bool takeNow =
            right == before.entries.Size() ||
            (left < now.entries.Size() && prefab_editor_detail::OverrideBytesLess(
                                              now.entries[left].key, before.entries[right].key));
        const bool takeBefore = left == now.entries.Size() ||
                                (right < before.entries.Size() &&
                                 prefab_editor_detail::OverrideBytesLess(before.entries[right].key,
                                                                         now.entries[left].key));
        if (takeNow) {
            const KeyedEntry& entry = now.entries[left++];
            if (auto added = AddKey(unit, keyKind, entry.key, false, valueWire, entry.value);
                !added) {
                return added;
            }
        } else if (takeBefore) {
            const KeyedEntry& entry = before.entries[right++];
            if (auto added = AddKey(unit, keyKind, entry.key, true, 0, {}); !added) {
                return added;
            }
        } else {
            const KeyedEntry& current = now.entries[left++];
            const KeyedEntry& old = before.entries[right++];
            auto same = set ? Result<bool>::Success(true)
                            : SameWireValue(allocator_, now.valueWire, current.value,
                                            before.valueWire, old.value);
            if (!same) {
                return Result<void>::Failure(same.Error());
            }

            if (!same.Value()) {
                if (auto added =
                        AddKey(unit, keyKind, current.key, false, valueWire, current.value);
                    !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

bool Collector::MarkExplicit(Span<const Guid> unit) noexcept {
    usize index = 0;
    if (!explicitUnits_->Find(unit, index)) {
        return false;
    }

    explicitUsed_[index] = 1;
    return true;
}

Result<void> Collector::CollectExplicit() noexcept {
    // 쓰지 못한 명시 단위(건너뛰는 단위 — 최상위 root 배치 필드, 스키마가 바뀌어 없는 단위·key
    // 단위가 된 필드)는 기록하지 않고 노드마다 진단 하나, 수는 로그로 남긴다.
    usize unusedUnits = 0;
    for (const uint8 used : explicitUsed_) {
        unusedUnits += used == 0 ? 1 : 0;
    }

    if (unusedUnits != 0) {
        Log::Warning(LogPrefabCollect,
                     "Prefab collect node {Node} has {Count} explicit override units it cannot "
                     "record",
                     node_, unusedUnits);
        if (auto reported = AddBodyIssue(node_); !reported) {
            return reported;
        }
    }

    // 명시 key는 (field, keyKind, key) 순이라 필드마다 한 묶음으로 병합한다.
    usize unusableKeys = 0;
    usize begin = 0;
    while (begin < explicitKeys_.Size()) {
        usize end = begin + 1;
        while (end < explicitKeys_.Size() &&
               explicitKeys_[end].field == explicitKeys_[begin].field) {
            ++end;
        }

        if (auto run = CollectExplicitField(begin, end, unusableKeys); !run) {
            return run;
        }

        begin = end;
    }

    if (unusableKeys == 0) {
        return Result<void>::Success();
    }

    Log::Warning(LogPrefabCollect,
                 "Prefab collect node {Node} has {Count} explicit override keys it cannot record",
                 node_, unusableKeys);
    return AddBodyIssue(node_, PrefabOverrideEntryKind::Key);
}

Result<void> Collector::CollectExplicitField(usize begin, usize end, usize& unusableKeys) noexcept {
    const Guid fieldId = explicitKeys_[begin].field;
    const FieldSchema* field = FindField(*schema_, fieldId);
    bool skipped = false;
    for (usize index = 0; index < skippedCount_; ++index) {
        skipped = skipped || skipped_[index] == fieldId;
    }

    if (field == nullptr || skipped || !IsPrefabKeyField(*field) ||
        (field->flags & (PrefabSpawnSkippedFlags | static_cast<uint32>(FieldFlags::Transient))) !=
            0) {
        unusableKeys += end - begin;
        return Result<void>::Success();
    }

    // 원형과 wire가 달라 필드 통째 값으로 기록했으면 그 값이 key를 모두 덮는다.
    const Guid path[] = {fieldId};
    for (usize index = valuesStart_; index < out_.values.Size(); ++index) {
        if (SamePath(out_.values[index].path.View(), path)) {
            return Result<void>::Success();
        }
    }

    const bool set = field->value.kind == ValueKind::Set;
    const uint32 kind = static_cast<uint32>(set ? field->element.kind : field->key.kind);
    // 차이로 이미 기록한 key(위치 — 아래 AddKey가 out_.keys 끝에 붙여도 그대로다)와 인스턴스
    // 항목을 key byte 순으로 맞춰 걷는다(명시 key 수·항목 수에 선형 — 리뷰).
    Array<usize> recorded(allocator_);
    for (usize index = keysStart_; index < out_.keys.Size(); ++index) {
        const PrefabKeyOverride& entry = out_.keys[index];
        if (entry.keyKind == kind && SamePath(entry.path.View(), path) &&
            !recorded.TryPushBack(index)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    recorded.Sort([&](usize left, usize right) noexcept {
        return prefab_editor_detail::OverrideBytesLess(out_.keys[left].key.View(),
                                                       out_.keys[right].key.View());
    });
    KeyedEntries entries(allocator_);
    RecordUnit instance;
    bool present = false;
    if (auto found = instanceIndex_.Find(path, instance, present); !found) {
        return found;
    }

    if (present) {
        if (auto read = ReadKeyedEntries(instance.wireType, instance.payload, entries); !read) {
            return read;
        }
    }

    entries.entries.Sort([](const KeyedEntry& left, const KeyedEntry& right) noexcept {
        return prefab_editor_detail::OverrideBytesLess(left.key, right.key);
    });
    const usize recordedCount = recorded.Size();
    usize nextRecorded = 0;
    usize nextEntry = 0;
    for (usize index = begin; index < end; ++index) {
        const PrefabExplicitKey& key = explicitKeys_[index];
        if (key.keyKind != kind) {
            ++unusableKeys;
            continue;
        }

        const Span<const uint8> wire = key.key.View();
        while (nextRecorded < recordedCount &&
               prefab_editor_detail::OverrideBytesLess(out_.keys[recorded[nextRecorded]].key.View(),
                                                       wire)) {
            ++nextRecorded;
        }

        if (nextRecorded < recordedCount &&
            prefab_editor_detail::OverrideSameBytes(out_.keys[recorded[nextRecorded]].key.View(),
                                                    wire)) {
            continue;
        }

        while (nextEntry < entries.entries.Size() &&
               prefab_editor_detail::OverrideBytesLess(entries.entries[nextEntry].key, wire)) {
            ++nextEntry;
        }

        // 인스턴스에 있으면 지금 값으로 넣기·쓰기, 없으면 지움이다(원형에 없어도 — 3.5절 D16).
        const bool exists =
            nextEntry < entries.entries.Size() &&
            prefab_editor_detail::OverrideSameBytes(entries.entries[nextEntry].key, wire);
        auto added = exists ? AddKey(path, kind, wire, false, set ? 0u : entries.valueWire,
                                     entries.entries[nextEntry].value)
                            : AddKey(path, kind, wire, true, 0, {});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool Collector::DroppedBySpawn(const RecordEventBinding& binding) noexcept {
    if (binding.target == 0 || binding.target > table_.Size() || alive_[binding.target - 1] == 0) {
        return true;
    }

    // untracked spawn은 함수를 못 찾은 바인딩을 버린다(keepUnresolvedEventBindings 거짓).
    const TypeId type = expected_[binding.target - 1].Schema().id;
    return !registry_.Types().FindFunction(type, binding.function);
}

Result<void> Collector::CompareEvents() noexcept {
    // Event 필드 바인딩은 수집하지 않는다(P4-D11 — PF5). 원형 값은 본문뿐이다(기준 Record에는
    // 이벤트가 없고 바인딩 없는 이벤트는 쓰지 않는다). 항목으로 비교하고 spawn이 만들지 않는 원형
    // 바인딩(지운 노드 대상·사라진 함수)은 차이로 보지 않는다 — 고치지 않은 Event에 진단이 나지
    // 않게.
    auto byBinding = [](const RecordEventBinding& left, const RecordEventBinding& right) noexcept {
        return left.target != right.target ? left.target < right.target
                                           : GuidLess(left.function, right.function);
    };
    Array<RecordEventBinding> now(allocator_);
    Array<RecordEventBinding> before(allocator_);
    for (const FieldSchema& field : schema_->fields) {
        if (!IsEventField(field)) {
            continue;
        }

        const Guid path[] = {field.id};
        RecordUnit instance;
        bool present = false;
        if (auto found = instanceIndex_.Find(path, instance, present); !found) {
            return found;
        }

        RecordUnit archetype;
        bool known = false;
        if (auto found = ArchetypeUnit(path, archetype, known); !found) {
            return found;
        }

        now.Clear();
        before.Clear();
        if (present) {
            if (auto read =
                    ReadRecordEventBindings(allocator_, instance.wireType, instance.payload, now);
                !read) {
                return read;
            }

            // 대상이 죽은 바인딩(번호 0 — 정리 전 지운 노드)은 다시 spawn해도 생기지 않는다.
            usize kept = 0;
            for (usize index = 0; index < now.Size(); ++index) {
                if (now[index].target != 0) {
                    now[kept++] = now[index];
                }
            }

            (void)now.TryResize(kept);
        }

        if (known) {
            Array<RecordEventBinding> stored(allocator_);
            if (auto read = ReadRecordEventBindings(allocator_, archetype.wireType,
                                                    archetype.payload, stored);
                !read) {
                return read;
            }

            for (const RecordEventBinding& binding : stored) {
                if (!DroppedBySpawn(binding) && !before.TryPushBack(binding)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        now.Sort(byBinding);
        before.Sort(byBinding);
        bool same = now.Size() == before.Size();
        for (usize index = 0; same && index < now.Size(); ++index) {
            same = now[index].target == before[index].target &&
                   now[index].function == before[index].function;
        }

        if (same) {
            continue;
        }

        if (auto reported = AddBodyIssue(node_); !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> Collector::AddValue(Span<const Guid> path, const RecordUnit& unit) noexcept {
    recorded_ = true;
    PrefabValueOverride value(allocator_);
    value.address = static_cast<uint32>(node_ + 1);
    value.wireType = unit.wireType;
    if (!value.path.TryAppend(path) || !value.payload.TryAppend(unit.payload) ||
        !out_.values.TryPushBack(Move(value))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> Collector::AddKey(Span<const Guid> path, uint32 keyKind, Span<const uint8> key,
                               bool removed, uint32 valueWire, Span<const uint8> value) noexcept {
    recorded_ = true;
    PrefabKeyOverride entry(allocator_);
    entry.address = static_cast<uint32>(node_ + 1);
    entry.keyKind = keyKind;
    entry.removed = removed;
    entry.valueWireType = valueWire;
    if (!entry.path.TryAppend(path) || !entry.key.TryAppend(key) || !entry.value.TryAppend(value) ||
        !out_.keys.TryPushBack(Move(entry))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> Collector::AddTypeVersion(const TypeSchema& schema) noexcept {
    for (const PrefabTypeVersion& existing : out_.typeVersions) {
        if (existing.type == schema.id) {
            return Result<void>::Success();
        }
    }

    if (!out_.typeVersions.TryPushBack(PrefabTypeVersion{schema.id, schema.version})) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

void Collector::Sort() noexcept {
    out_.values.Sort(prefab_editor_detail::ValueOverrideLess);
    out_.keys.Sort(prefab_editor_detail::KeyOverrideLess);
    out_.typeVersions.Sort(
        [](const PrefabTypeVersion& left, const PrefabTypeVersion& right) noexcept {
            return GuidLess(left.type, right.type);
        });
}

Result<void> Collector::ReportEditScope() noexcept {
    // 항목의 최상위 필드가 원형에서만 고치는 필드면 진단한다(3.11절 — 값은 기록한다). 위치는 정렬
    // 뒤 항목 위치다.
    auto report = [&](PrefabOverrideEntryKind kind, usize entry, uint32 address,
                      const Guid& field) noexcept -> Result<void> {
        // 수집의 값·key 항목은 모두 원형 노드 주소다(AddValue·AddKey가 node_ + 1로 만든다 — 추가
        // 노드 값은 added Record다, 옮긴 원형 주소는 이 검사 뒤에 합친다). 어기면 계약 위반이다.
        if (address == 0 || address > table_.Size()) {
            platform::Fatal("Prefab collect: value or key entry address is not an archetype node");
        }

        const FieldSchema* found = FindField(expected_[address - 1].Schema(), field);
        if (found == nullptr || found->editor == nullptr ||
            found->editor->scope != EditScope::Archetype) {
            return Result<void>::Success();
        }

        PrefabOverrideIssue issue;
        issue.code = AssetDiagnosticCode::PrefabEditScopeViolation;
        issue.kind = kind;
        issue.entry = static_cast<uint32>(entry);
        issue.node = archetype_.NodeInfo()[address - 1].node;
        issue.path = archetype_.NodePaths()[address - 1];
        return issues_.TryPushBack(issue) ? Result<void>::Success()
                                          : Result<void>::Failure(ErrorCode::OutOfMemory);
    };

    for (usize index = 0; index < out_.values.Size(); ++index) {
        const PrefabValueOverride& value = out_.values[index];
        if (auto reported =
                report(PrefabOverrideEntryKind::Value, index, value.address, value.path[0]);
            !reported) {
            return reported;
        }
    }

    for (usize index = 0; index < out_.keys.Size(); ++index) {
        const PrefabKeyOverride& key = out_.keys[index];
        if (auto reported = report(PrefabOverrideEntryKind::Key, index, key.address, key.path[0]);
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

void ClearSet(PrefabOverrideSet& set) noexcept {
    set.addresses.Clear();
    set.archetypeNodes = 0;
    set.values.Clear();
    set.keys.Clear();
    set.added.Clear();
    set.removed.Clear();
    set.typeVersions.Clear();
}

} // namespace

Result<void> CollectPrefabOverrides(PrefabWorld& prefabs, const PrefabArchetype& archetype,
                                    const PrefabCollectInput& input, PrefabOverrideSet& out,
                                    Array<PrefabOverrideIssue>* issues,
                                    AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    ClearSet(out);
    if (input.numbers != nullptr) {
        input.numbers->Clear();
    }

    if (input.carriedOut != nullptr) {
        input.carriedOut->Clear();
    }

    if (input.topRoots != nullptr) {
        input.topRoots->Clear();
    }

    if (input.frameMismatches != nullptr) {
        *input.frameMismatches = 0;
    }

    auto fail = [&](ErrorCode error, AssetDiagnosticCode code) noexcept {
        ClearSet(out);
        if (input.numbers != nullptr) {
            input.numbers->Clear();
        }

        if (input.carriedOut != nullptr) {
            input.carriedOut->Clear();
        }

        if (input.topRoots != nullptr) {
            input.topRoots->Clear();
        }

        if (failure != nullptr) {
            failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
            failure->error = error;
            failure->asset = archetype.Asset();
        }

        return Result<void>::Failure(error);
    };

    if (archetype.Configuration() != ClassDefaultsConfiguration::Editor) {
        Log::Error(LogPrefabCollect, "Prefab collect needs an editor archetype");
        return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
    }

    if (input.nodes.Size() != archetype.NodeInfo().Size()) {
        Log::Error(LogPrefabCollect,
                   "Prefab collect got {Nodes} node handles for {Expected} archetype nodes",
                   input.nodes.Size(), archetype.NodeInfo().Size());
        return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
    }

    // 층 원형은 spawn에 준 집합의 NestedInstance가 층 표와 같아야 한다(15.29.15절 — 평범한 원형은
    // NestedInstance 없는 집합).
    const Span<const PrefabLayeredNested> layered = archetype.LayeredNested();
    if (!layered.IsEmpty() && input.spawned == nullptr) {
        Log::Error(LogPrefabCollect,
                   "Prefab collect of a layered archetype needs the overrides it was spawned with");
        return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
    }

    if (StringView reason;
        input.spawned != nullptr && !MatchPrefabLayeredNested(layered, *input.spawned, &reason)) {
        Log::Error(LogPrefabCollect,
                   "Prefab collect spawned overrides do not match the archetype's nested "
                   "instances: {Reason}",
                   reason);
        return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
    }

    // 흡수한 층 G는 spawn에 준 층 표의 것이어야 한다(다른 G를 주면 호출자 잘못이다).
    for (const Guid& absorbed : input.absorbedNested) {
        bool listed = false;
        for (const PrefabLayeredNested& layer : layered) {
            listed = listed || layer.node == absorbed;
        }

        if (!listed) {
            Log::Error(LogPrefabCollect,
                       "Prefab collect was told to absorb nested layer {Layer}, which the "
                       "archetype's nested instances do not hold",
                       absorbed);
            return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
        }
    }

    Allocator& allocator = prefabs.GetAllocator();
    World& world = prefabs.GetWorld();
    ObjectAccessScope scope(world.Access());
    Array<PrefabOverrideIssue> local(allocator);
    // issues가 null이면 성공·실패 모두 끝에 로그로 남긴다(spawn IssueLog와 같은 규칙).
    struct LocalLog {
        AssetId asset;
        const Array<PrefabOverrideIssue>* issues;
        ~LocalLog() {
            if (issues != nullptr) {
                LogPrefabOverrideIssues(asset, issues->View());
            }
        }
    } localLog{archetype.Asset(), issues == nullptr ? &local : nullptr};
    // 진단은 끝에 붙이고 실패해도 그때까지 붙인 것을 남긴다(13.6절과 같다).
    Array<PrefabOverrideIssue>& sink = issues != nullptr ? *issues : local;
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    {
        Collector collector(allocator, world, archetype, input, out, sink);
        if (auto ran = collector.Run(code); !ran) {
            return fail(ran.Error(), code);
        }

        if (input.topRoots != nullptr) {
            if (auto emitted = collector.EmitTopRoots(*input.topRoots); !emitted) {
                return fail(emitted.Error(), AssetDiagnosticCode::None);
            }
        }

        if (input.numbers != nullptr) {
            *input.numbers = Move(collector.Numbers());
        }

        if (input.frameMismatches != nullptr) {
            *input.frameMismatches = static_cast<uint32>(collector.FrameMismatches());
        }
    }

    if (auto valid =
            ValidatePrefabOverrideSet(allocator, out, PrefabOverrideSource::Caller, failure);
        !valid) {
        ClearSet(out);
        if (input.numbers != nullptr) {
            input.numbers->Clear();
        }

        if (input.carriedOut != nullptr) {
            input.carriedOut->Clear();
        }

        if (input.topRoots != nullptr) {
            input.topRoots->Clear();
        }

        return valid;
    }

    return Result<void>::Success();
}

} // namespace rocks
