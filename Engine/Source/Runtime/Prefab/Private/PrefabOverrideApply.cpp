#include <Core/Diagnostics/Log.h>
#include <Core/Encoding/ByteReader.h>
#include <Object/FieldValueWire.h>
#include <Object/PathKey.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Core/Text/NamePool.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <ObjectSerialization/PartialRecord.h>
#include <Prefab/PrefabLimits.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>

#include "PrefabOverrideApply.h"

// override 항목 적용이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.6절·13.6.1절 PF4d1). 값 항목은
// 단위 부분 Record(MakeUnitRecord + ApplyPartialRecord), key 항목은 staged 경로 연산이다. 고아·검토
// 항목은 진단만 남기고 넘어가며, 형식 규칙 위반(소유 목록·Event·spawn이 정하는 단위·key 항목
// 규칙)은 InvalidArgument·PrefabOverridePathInvalid로 spawn을 실패시킨다.
namespace rocks::prefab_override_apply {

namespace {

constexpr LogCategory LogPrefabOverride{"Prefab"};
constexpr usize Float32Bytes = 4;
constexpr usize Float64Bytes = 8;
// 이름 겹침 접미 번호의 10진 자릿수 상한이다(uint32).
constexpr usize MaxSuffixDigits = 10;

// 실효 이름(도구 이름, 없으면 C++ 이름 — 경로 이름과 같다)이 name인 필드의 ID다. 생성 스키마라
// 늘 있다 — 없으면 Fatal(P4-D10 판정이 조용히 꺼지지 않게).
Guid FindFieldId(Span<const FieldSchema> fields, StringView name) noexcept {
    for (const FieldSchema& field : fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("Prefab override: reflected field missing from generated schema");
}

// typeVersions(TypeId 정렬)에서 type 행의 버전이다(없으면 false).
bool FindTypeVersion(Span<const PrefabTypeVersion> versions, const Guid& type,
                     uint32& version) noexcept {
    usize low = 0;
    usize high = versions.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(versions[middle].type, type)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low == versions.Size() || !(versions[low].type == type)) {
        return false;
    }

    version = versions[low].version;
    return true;
}

// key 단위 Map의 값 종류인지다(13.6.1절 — Registry 없이 wire에서 FieldValue를 만든다).
bool KeyedMapValueKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Bool:
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::Enum:
    case ValueKind::Float32:
    case ValueKind::Float64:
    case ValueKind::Guid:
    case ValueKind::AssetId:
    case ValueKind::Utf8String:
        return true;
    default:
        return false;
    }
}

// Map 값 payload(KeyedMapValueKind 종류의 정규형)를 out으로 읽는다. 정규형이 아니면 CorruptData.
Result<void> ReadMapValue(const ValueType& type, Span<const uint8> payload,
                          FieldValue& out) noexcept {
    out.kind = type.kind;
    out.present = true;
    if (type.kind == ValueKind::Float32 || type.kind == ValueKind::Float64) {
        const usize size = type.kind == ValueKind::Float32 ? Float32Bytes : Float64Bytes;
        if (payload.Size() != size) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        ByteReader reader(payload);
        if (type.kind == ValueKind::Float32) {
            out.float32 = reader.ReadF32LE();
        } else {
            out.float64 = reader.ReadF64LE();
        }

        return Result<void>::Success();
    }

    // 나머지 종류는 PathKey 정규형과 같은 byte다(Object/PathKey.h).
    auto read = ReadPathKey(PathKey{type.kind, payload});
    if (!read) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const PathKeyValue& value = read.Value();
    out.boolean = value.boolean;
    out.unsignedInteger = value.unsignedInteger;
    out.signedInteger = value.signedInteger;
    out.guid = value.guid;
    out.type = type.kind == ValueKind::Enum ? type.type : TypeId{};
    if (type.kind == ValueKind::Utf8String) {
        return out.string.TryAssign(value.text);
    }

    return Result<void>::Success();
}

// 에디터 데이터를 뺀 빌드에서 path(최상위 필드, 그 뒤 비Atomic struct 멤버) 중 스키마에 없는 단계가
// EditorOnly 필드 ID인지다(있는 단계·그 밖의 없는 단계는 거짓).
bool MissingEditorOnlyStep(const TypeLease& lease, Span<const Guid> path) noexcept {
    StructView view{};
    for (usize step = 0; step < path.Size(); ++step) {
        const bool top = step == 0;
        const TypeSchema& owner = top ? lease.Schema() : view.Schema();
        const usize index = top ? lease.FieldIndex(path[step]) : view.FieldIndex(path[step]);
        if (index == TypeLease::NoField) {
            return IsEditorOnlyFieldId(owner, path[step]);
        }

        view = top ? lease.FieldStruct(index) : view.FieldStruct(index);
        if (view.IsEmpty() && step + 1 < path.Size()) {
            return false;
        }
    }

    return false;
}

} // namespace

Result<void> BuildOverridePlan(const PrefabArchetype& archetype, TypeRegistry& types,
                               const PrefabOverrideSet& set, bool cooked, OverridePlan& out,
                               AssetDiagnosticCode& rejection) noexcept {
    rejection = AssetDiagnosticCode::None;
    out.set = &set;
    out.nodes.Clear();
    out.skip.Clear();
    out.roots.Clear();
    out.rootGuids.Clear();
    out.added.Clear();
    const Span<const PrefabNodeInfo> info = archetype.NodeInfo();
    const Span<const uint32> roots = archetype.Roots();
    out.archetypeCount = static_cast<uint32>(info.Size());
    const usize rootCapacity = roots.Size() + set.added.Size();
    if (!out.nodes.TryReserve(set.archetypeNodes) || !out.roots.TryReserve(rootCapacity) ||
        !out.rootGuids.TryReserve(rootCapacity) || !out.added.TryReserve(set.added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < set.archetypeNodes; ++index) {
        auto found = archetype.FindNode(set.addresses[index].node);
        (void)out.nodes.TryPushBack(found ? found.Value() : MissingNode);
    }

    // 삭제 표지: 사라진 노드 삭제는 목적 달성이라 넘긴다. 선언 subobject는 소유 객체가 늘 만든다.
    if (!set.removed.IsEmpty()) {
        if (!out.skip.TryReserve(info.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < info.Size(); ++index) {
            (void)out.skip.TryPushBack(0);
        }

        for (const uint32 address : set.removed) {
            const uint32 node = out.nodes[address - 1];
            if (node == MissingNode) {
                continue;
            }

            if (info[node].kind == PrefabNodeKind::ClassSubobject) {
                Log::Error(LogPrefabOverride,
                           "Prefab override removes declared subobject node {Address}; remove its "
                           "owner instead",
                           address);
                rejection = AssetDiagnosticCode::PrefabRemoveNotAllowed;
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            out.skip[node] = 1;
        }
    }

    // 추가 노드 타입과 모양(13.6.3절): 부모 0인 Object는 이름 없는 Actor(추가 루트), 부모가 있는
    // Object는 이름 있는 Actor 아닌 객체다. 모르는 타입은 적용 때 고아다(모양은 이름만 본다).
    auto rejectShape = [&](uint32 index) noexcept {
        Log::Error(LogPrefabOverride,
                   "Prefab override added node {Index} has an invalid shape: a top-level added "
                   "node must be an unnamed actor and a parented one a named non-actor",
                   index);
        rejection = AssetDiagnosticCode::PrefabOverridePathInvalid;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };
    for (uint32 index = 0; index < set.added.Size(); ++index) {
        const PrefabAddedNode& node = set.added[index];
        AddedNodePlan plan;
        if (node.kind == PrefabAddedNodeKind::Object) {
            auto lease = types.Acquire(node.type);
            if (!lease && lease.Error() == ErrorCode::TypeMismatch) {
                Log::Error(LogPrefabOverride,
                           "Prefab override added node {Index} type is not a class", index);
                rejection = AssetDiagnosticCode::PrefabOverridePathInvalid;
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (!lease && lease.Error() != ErrorCode::NotFound) {
                return Result<void>::Failure(lease.Error());
            }

            if (lease) {
                plan.known = true;
                plan.actor = lease.Value().IsNativeA(NativeTypeKey<Actor>());
                plan.lease = Move(lease.Value());
            }

            const bool named = !node.name.IsNone();
            const bool top = node.parent == 0;
            if (top ? (named || (plan.known && !plan.actor)) : (!named || plan.actor)) {
                return rejectShape(index);
            }
        } else {
            // 소유 노드는 앞 추가 Object 노드다(검증 규칙).
            const AddedNodePlan& owner = out.added[node.parent - set.archetypeNodes - 1];
            if (owner.known) {
                const TypeSchema& schema = owner.lease.Schema();
                for (usize entry = 0; entry < schema.subobjects.Size() && !plan.known; ++entry) {
                    if (schema.subobjects[entry].id != node.subobject) {
                        continue;
                    }

                    auto lease = types.Acquire(schema.subobjects[entry].type);
                    if (!lease) {
                        return Result<void>::Failure(lease.Error());
                    }

                    plan.known = true;
                    plan.subobjectIndex = static_cast<uint32>(entry);
                    plan.lease = Move(lease.Value());
                }
            }
        }

        // Record 버전이 다르면 검토다(P4-D4). 선언 subobject는 소유 객체가 늘 만들어 따로 뺄 수
        // 없으므로 소유 추가 Object도 만들지 않는다(Record 없이 생성자 값만 둔 객체가 Required를
        // 어기지 않게 — 13.6.3절).
        if (plan.known && !node.record.IsEmpty() &&
            node.schemaVersion != plan.lease.Schema().version) {
            plan.reviewed = true;
            if (node.kind == PrefabAddedNodeKind::DeclaredSubobject) {
                out.added[node.parent - set.archetypeNodes - 1].reviewed = true;
            }
        }

        // Cooked의 EditorOnly 타입 노드와 걷어 낸 노드의 자손은 걷어 낸다(13.6.4절 — 부모는 앞
        // 주소라 이미 정했다).
        if (cooked) {
            const bool parentStripped = node.parent > set.archetypeNodes &&
                                        out.added[node.parent - set.archetypeNodes - 1].stripped;
            plan.stripped = parentStripped || (plan.known && HasFlag(plan.lease.Schema().flags,
                                                                     TypeFlags::EditorOnly));
        }

        (void)out.added.TryPushBack(Move(plan));
    }

    // 실효 루트: 루트는 Outer가 그래프 밖이라 직접 표지로만 지워진다. 추가 루트는 그 뒤 주소
    // 순이다.
    for (const uint32 root : roots) {
        if (out.skip.IsEmpty() || out.skip[root] == 0) {
            (void)out.roots.TryPushBack(root);
            (void)out.rootGuids.TryPushBack(info[root].node);
        }
    }

    for (uint32 index = 0; index < set.added.Size(); ++index) {
        if (set.added[index].kind == PrefabAddedNodeKind::Object && set.added[index].parent == 0 &&
            out.added[index].known && !out.added[index].stripped && !out.added[index].reviewed) {
            (void)out.roots.TryPushBack(out.archetypeCount + index);
            (void)out.rootGuids.TryPushBack(set.addresses[set.archetypeNodes + index].node);
        }
    }

    if (out.roots.IsEmpty()) {
        Log::Error(LogPrefabOverride, "Prefab override removes every root of the instance");
        rejection = AssetDiagnosticCode::PrefabRemoveNotAllowed;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

OverrideApply::OverrideApply(Allocator& allocator, ObjectRegistry& registry,
                             ObjectAccessContext access, const OverridePlan& plan,
                             Span<const PrefabNodeInfo> nodeInfo, uint32 skippedFlags, bool cooked,
                             FieldCodecHooks* requiredHooks,
                             Array<PrefabOverrideIssue>* issues) noexcept
    : allocator_(allocator), registry_(registry), access_(access), plan_(plan), info_(nodeInfo),
      skippedFlags_(skippedFlags), cooked_(cooked),
      editorFlags_(cooked ? static_cast<uint32>(FieldFlags::EditorOnly) : 0u),
      requiredHooks_(requiredHooks), sink_(issues), local_(allocator), pending_(allocator),
      added_(allocator), created_(allocator), effective_(allocator), suffixes_(allocator),
      roots_(allocator), bodyReported_(allocator) {
    if (sink_ == nullptr) {
        sink_ = &local_;
    }

    entityGuidField_ = FindFieldId(GeneratedType<Actor>::Schema().fields, "entityGuid");
    relativeTransformField_ =
        FindFieldId(GeneratedType<SceneComponent>::Schema().fields, "relativeTransform");
    attachParentField_ =
        FindFieldId(GeneratedType<SceneComponent>::Schema().fields, "attachParent");
}

void OverrideApply::LogLocalIssues(AssetId asset) const noexcept {
    if (sink_ != &local_) {
        return;
    }

    // 종류·코드마다 한 줄(개수와 첫 노드)이다. 진단 수는 항목 수 이하라 두 겹 훑기로 충분하다.
    for (usize index = 0; index < local_.Size(); ++index) {
        const PrefabOverrideIssue& issue = local_[index];
        bool seen = false;
        for (usize earlier = 0; earlier < index && !seen; ++earlier) {
            seen = local_[earlier].code == issue.code && local_[earlier].kind == issue.kind;
        }

        if (seen) {
            continue;
        }

        usize count = 0;
        for (usize later = index; later < local_.Size(); ++later) {
            count += local_[later].code == issue.code && local_[later].kind == issue.kind ? 1 : 0;
        }

        Log::Warning(LogPrefabOverride,
                     "Prefab {Prefab} override: {Count} entries of kind {Kind} reported {Code} "
                     "(first node {NodeHigh}:{NodeLow})",
                     asset.value, count, static_cast<uint32>(issue.kind),
                     AssetDiagnosticName(issue.code), issue.node.high, issue.node.low);
    }
}

Guid OverrideApply::NodeGuid(usize node) const noexcept {
    if (node < info_.Size()) {
        return info_[node].node;
    }

    return plan_.set->addresses[plan_.set->archetypeNodes + (node - info_.Size())].node;
}

Result<void> OverrideApply::AddBodyIssue(usize node) noexcept {
    const usize count = info_.Size() + plan_.set->added.Size();
    if (node >= count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (bodyReported_.IsEmpty()) {
        if (auto resized = bodyReported_.TryResize(count); !resized) {
            return resized;
        }
    }

    if (bodyReported_[node] != 0) {
        return Result<void>::Success();
    }

    PrefabOverrideIssue issue;
    issue.code = AssetDiagnosticCode::PrefabReferenceToRemovedNode;
    issue.kind = PrefabOverrideEntryKind::Removed;
    issue.entry = PrefabOverrideBodyEntry;
    issue.node = NodeGuid(node);
    if (!sink_->TryPushBack(issue)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    bodyReported_[node] = 1;
    return Result<void>::Success();
}

Result<void> OverrideApply::ReportBodyReferences(const WorldBodyStage& stage) noexcept {
    // 원형 본문 노드 수 = 노드 정보 수다(원형 계약 — 다르면 호출자 잘못이다).
    if (stage.NodeCount() != info_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize node = 0; node < info_.Size(); ++node) {
        auto summary = stage.NodeSummary(node);
        if (!summary) {
            return Result<void>::Failure(summary.Error());
        }

        if (summary.Value().removedReferences == 0) {
            continue;
        }

        if (auto added = AddBodyIssue(node); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> OverrideApply::AfterApply(ConstructionContext& transaction,
                                       Span<const ObjectHandle> nodes, void* user) noexcept {
    return static_cast<OverrideApply*>(user)->Run(transaction, nodes);
}

Result<void> OverrideApply::Run(ConstructionContext& transaction,
                                Span<const ObjectHandle> nodes) noexcept {
    nodes_ = nodes;
    const PrefabOverrideSet& set = *plan_.set;
    // 1. 추가 노드 생성과 Record(13.6.3절) → 2. 값 항목 → 3. key 항목 → 4. 추가 노드 Required.
    if (auto created = CreateAdded(transaction); !created) {
        return created;
    }

    if (auto recorded = ApplyAddedRecords(transaction); !recorded) {
        return recorded;
    }

    for (uint32 index = 0; index < set.values.Size(); ++index) {
        if (auto applied = ApplyValue(transaction, index); !applied) {
            return applied;
        }
    }

    for (uint32 index = 0; index < set.keys.Size(); ++index) {
        if (auto applied = ApplyKey(transaction, index); !applied) {
            return applied;
        }
    }

    if (!created_.IsEmpty()) {
        FieldDecodePolicy policy;
        policy.skippedFlags = skippedFlags_ | editorFlags_;
        if (auto checked = CheckStagedRequired(allocator_, transaction, created_.View(), policy,
                                               requiredHooks_);
            !checked) {
            return checked;
        }
    }

    // 실효 노드 = 원형 Stage 노드 + 추가 노드다.
    effective_.Clear();
    if (!effective_.TryReserve(nodes.Size() + added_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    (void)effective_.TryAppend(nodes);
    (void)effective_.TryAppend(added_.View());
    return Result<void>::Success();
}

ObjectHandle OverrideApply::HandleOf(uint32 address) const noexcept {
    const PrefabOverrideSet& set = *plan_.set;
    if (address > set.archetypeNodes) {
        const usize index = address - set.archetypeNodes - 1;
        return index < added_.Size() ? added_[index] : ObjectHandle{};
    }

    const uint32 node = plan_.nodes[address - 1];
    return node == MissingNode ? ObjectHandle{} : nodes_[node];
}

Result<void> OverrideApply::ChooseName(ConstructionContext& transaction, ObjectHandle outer,
                                       uint32 index, String& name) noexcept {
    const PrefabAddedNode& node = plan_.set->added[index];
    NamePool* names = registry_.Names();
    if (names == nullptr) {
        // 이름 있는 노드를 담는 World는 이름 pool이 있어야 한다(엔진 World는 늘 있다 — 계약 위반).
        platform::Fatal("Prefab override: added node has a name but the world has no name pool");
    }

    auto lease = names->Acquire(node.name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    if (auto assigned = name.TryAssign(lease.Value().View()); !assigned) {
        return assigned;
    }

    // 이름이 비었으면 쓴다(공개 전 객체 포함 — Create의 이름 충돌은 트랜잭션을 고정하므로 먼저
    // 본다). 형식 위반은 항목 규칙 위반이다.
    auto taken = [&]() noexcept -> Result<bool> {
        auto found = transaction.FindChild(outer, name.View());
        if (found) {
            return Result<bool>::Success(true);
        }

        if (found.Error() == ErrorCode::NotFound) {
            return Result<bool>::Success(false);
        }

        if (found.Error() == ErrorCode::InvalidArgument) {
            Log::Error(LogPrefabOverride, "Prefab override added node {Index} name is not valid",
                       index);
            failure_ = AssetDiagnosticCode::PrefabOverridePathInvalid;
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<bool>::Failure(found.Error());
    };

    auto first = taken();
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    if (!first.Value()) {
        return Result<void>::Success();
    }

    // 겹치면 처음 빈 <이름>_<n>(n = 1부터)이다. 같은 부모·이름의 다음 후보를 기억해 앞서 고른
    // 접미 다음부터 본다(고른 접미까지는 모두 쓰였고 spawn 중 비지 않는다 — 결과는 처음부터 찾은
    // 것과 같고 같은 이름 k개가 FindChild k² 번이 되지 않는다). 형제 수보다 많이 돌 수 없다.
    const StringView base = lease.Value().View();
    const uint32 address = plan_.set->archetypeNodes + index + 1;
    const Guid key{(static_cast<uint64>(node.parent) << 32) | node.name.number, node.name.id};
    const uint32* remembered = suffixes_.Find(key);
    for (uint32 suffix = remembered != nullptr ? *remembered : 1; suffix != 0; ++suffix) {
        char digits[MaxSuffixDigits];
        usize length = 0;
        for (uint32 rest = suffix; rest != 0; rest /= 10) {
            digits[length++] = static_cast<char>('0' + rest % 10);
        }

        char reversed[MaxSuffixDigits + 1];
        reversed[0] = '_';
        for (usize digit = 0; digit < length; ++digit) {
            reversed[digit + 1] = digits[length - 1 - digit];
        }

        if (auto assigned = name.TryAssign(base); !assigned) {
            return assigned;
        }

        if (auto appended = name.TryAppend(StringView(reversed, length + 1)); !appended) {
            return appended;
        }

        auto used = taken();
        if (!used) {
            return Result<void>::Failure(used.Error());
        }

        if (!used.Value()) {
            if (auto kept = suffixes_.InsertOrAssign(key, suffix + 1); !kept) {
                return Result<void>::Failure(kept.Error());
            }

            return AddIssue(AssetDiagnosticCode::PrefabNodeNameConflict,
                            EntryRef{PrefabOverrideEntryKind::Added, index}, address);
        }
    }

    return Result<void>::Failure(ErrorCode::CapacityExceeded);
}

Result<void> OverrideApply::CreateAdded(ConstructionContext& transaction) noexcept {
    const PrefabOverrideSet& set = *plan_.set;
    added_.Clear();
    created_.Clear();
    suffixes_.Clear();
    if (!added_.TryResize(set.added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < set.added.Size(); ++index) {
        const PrefabAddedNode& node = set.added[index];
        const AddedNodePlan& plan = plan_.added[index];
        const EntryRef entry{PrefabOverrideEntryKind::Added, index};
        const uint32 address = set.archetypeNodes + index + 1;
        // Cooked에서 걷어 낸 노드는 진단 없이 만들지 않는다(13.6.4절).
        if (plan.stripped) {
            continue;
        }

        // 검토 노드는 만들지 않는다(대응이 정했다 — 원형 노드와 달리 남기지 않는다, 자손은 부모
        // 없음).
        if (plan.reviewed) {
            if (auto added =
                    AddIssue(AssetDiagnosticCode::PrefabOverrideNeedsReview, entry, address);
                !added) {
                return added;
            }

            continue;
        }

        // 부모가 사라졌거나 지웠거나 만들지 않았으면 만들지 않는다(그 자손도 같다).
        const ObjectHandle parent = node.parent == 0 ? ObjectHandle{} : HandleOf(node.parent);
        if (node.parent != 0 && parent.IsNull()) {
            if (auto added =
                    AddIssue(AssetDiagnosticCode::PrefabAddedNodeParentMissing, entry, address);
                !added) {
                return added;
            }

            continue;
        }

        if (!plan.known) {
            if (auto added = AddIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, entry, address);
                !added) {
                return added;
            }

            continue;
        }

        if (node.kind == PrefabAddedNodeKind::DeclaredSubobject) {
            // 소유 추가 노드를 만들 때 instancing이 이미 만들었다 — 묶기만 한다.
            auto declared = transaction.DeclaredSubobject(parent, plan.subobjectIndex);
            if (!declared) {
                return Result<void>::Failure(declared.Error());
            }

            added_[index] = declared.Value();
            continue;
        }

        String name(allocator_);
        if (node.parent != 0) {
            if (auto chosen = ChooseName(transaction, parent, index, name); !chosen) {
                return chosen;
            }
        }

        auto created = transaction.Create<Object>(plan.lease.Schema().id, parent, name.View());
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        ObjectHandle declared[MaxClassSubobjects];
        auto made = transaction.CreateDeclaredSubobjects(
            created.Value(), Span<ObjectHandle>(declared, MaxClassSubobjects));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        // Required 검사 대상은 만든 객체 전부다(선언 subobject는 노드로 묶지 않아도 만들어졌다).
        if (!created_.TryPushBack(created.Value()) ||
            !created_.TryAppend(Span<const ObjectHandle>(declared, made.Value()))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // Actor 아래 추가 Component는 그 Actor 소유 목록 끝에 붙는다(Record는 소유 목록을 담지
        // 않는다 — P4-D9). Component가 아닌 Inner는 Outer만 Actor다.
        if (!parent.IsNull() && plan.lease.IsNativeA(NativeTypeKey<Component>())) {
            auto owner = transaction.AcquireType(parent);
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            if (owner.Value().IsNativeA(NativeTypeKey<Actor>())) {
                if (auto appended = transaction.AppendToSubobjectList(parent, created.Value());
                    !appended) {
                    return appended;
                }
            }
        }

        added_[index] = created.Value();
    }

    return Result<void>::Success();
}

Result<void> OverrideApply::ApplyRecordResult(Result<void> applied, EntryRef entry, uint32 address,
                                              const char* what) noexcept {
    if (applied) {
        // 참조 진단은 항목마다 하나이고 node는 참조를 담은 노드다(13.6.1절 — 가리킨 노드가
        // 아니다).
        if (!pending_.IsEmpty()) {
            return AddIssue(AssetDiagnosticCode::PrefabReferenceToRemovedNode, entry, address);
        }

        return applied;
    }

    switch (applied.Error()) {
    case ErrorCode::NotFound:
        return AddIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, entry, address);
    case ErrorCode::TypeMismatch:
        return AddIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, entry, address);
    case ErrorCode::InvalidArgument:
    case ErrorCode::Unsupported:
        Log::Error(LogPrefabOverride,
                   "Prefab override {What} entry {Entry} cannot be applied to its object",
                   StringView(what), entry.index);
        return Reject(applied.Error(), AssetDiagnosticCode::PrefabOverridePathInvalid);
    default:
        return applied;
    }
}

Result<void> OverrideApply::ApplyAddedRecords(ConstructionContext& transaction) noexcept {
    const PrefabOverrideSet& set = *plan_.set;
    PartialRecordReferences references;
    references.resolve = &OverrideApply::ResolveReference;
    references.user = this;
    PartialRecordOptions options;
    options.limits = MakePrefabGraphLimits();
    options.policy.skippedFlags = skippedFlags_ | editorFlags_;
    // 추가 루트 Actor의 root component다(그 Actor Record를 쓴 뒤 모은다).
    HashSet<ObjectHandle> rootComponents(allocator_);
    for (uint32 index = 0; index < set.added.Size(); ++index) {
        const ObjectHandle object = added_[index];
        const PrefabAddedNode& node = set.added[index];
        const EntryRef entry{PrefabOverrideEntryKind::Added, index};
        const uint32 address = set.archetypeNodes + index + 1;
        if (object.IsNull()) {
            continue;
        }

        // 추가 루트 배치는 spawn이 정한다(P4-D10): 추가 루트 root component의 Record에
        // relativeTransform·부착 부모가 있으면 값 항목과 같이 규칙 위반이다. 추가 루트 Actor는
        // 그 Component보다 앞 주소라 Record(rootComponent)를 이미 썼다.
        if (!node.record.IsEmpty() && rootComponents.Contains(object)) {
            const Guid fields[] = {relativeTransformField_, attachParentField_};
            for (const Guid& field : fields) {
                RecordUnit unit;
                bool found = false;
                if (auto read = FindRecordUnit(allocator_, node.record.View(),
                                               Span<const Guid>(&field, 1), unit, found);
                    !read) {
                    return read;
                }

                if (found) {
                    Log::Error(LogPrefabOverride,
                               "Prefab override added node {Index} record places the root of an "
                               "added root actor, which spawn decides",
                               index);
                    return Reject(ErrorCode::InvalidArgument,
                                  AssetDiagnosticCode::PrefabOverridePathInvalid);
                }
            }
        }

        if (!node.record.IsEmpty()) {
            current_ = entry;
            pending_.Clear();
            if (auto result =
                    ApplyRecordResult(ApplyPartialRecord(allocator_, transaction, object,
                                                         node.record.View(), references, options),
                                      entry, address, "added node");
                !result) {
                return result;
            }
        }

        if (node.parent == 0 && plan_.added[index].actor) {
            auto actor = transaction.Get<Actor>(object);
            if (!actor) {
                return Result<void>::Failure(actor.Error());
            }

            const ObjectHandle root = actor.Value()->RootComponent();
            if (!root.IsNull()) {
                if (auto kept = rootComponents.Add(root); !kept) {
                    return Result<void>::Failure(kept.Error());
                }
            }
        }
    }

    // 추가 Actor의 entityGuid = NodeGuid다(P4-D10 — Remap이 찾는다, Record 값보다 뒤).
    const PathStep step{entityGuidField_};
    for (uint32 index = 0; index < set.added.Size(); ++index) {
        if (added_[index].IsNull() || !plan_.added[index].actor) {
            continue;
        }

        FieldValue guid(allocator_);
        guid.kind = ValueKind::Guid;
        guid.present = true;
        guid.guid = set.addresses[set.archetypeNodes + index].node;
        if (auto written =
                PathWrite(registry_, access_, PathTarget::Staged(transaction, added_[index]),
                          PropertyPath{Span<const PathStep>(&step, 1)}, guid);
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> OverrideApply::AddIssue(AssetDiagnosticCode code, EntryRef entry,
                                     uint32 address) noexcept {
    PrefabOverrideIssue issue;
    issue.code = code;
    issue.kind = entry.kind;
    issue.entry = entry.index;
    issue.node = plan_.set->addresses[address - 1].node;
    if (!sink_->TryPushBack(issue)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // Cooked는 고아·검토를 spawn 실패로 바꾼다(13.6.4절 — 진단은 붙인 뒤다). 고치기(이름 겹침)·
    // 경고(참조)는 진단만이다.
    const bool rejected = code == AssetDiagnosticCode::PrefabOverrideOrphaned ||
                          code == AssetDiagnosticCode::PrefabOverrideTypeMismatch ||
                          code == AssetDiagnosticCode::PrefabOverrideNeedsReview ||
                          code == AssetDiagnosticCode::PrefabAddedNodeParentMissing;
    if (cooked_ && rejected) {
        Log::Error(LogPrefabOverride,
                   "Prefab override entry {Entry} (kind {Kind}) is orphaned or needs review "
                   "(diagnostic {Code}); a cooked spawn rejects it",
                   entry.index, static_cast<uint32>(entry.kind), static_cast<uint32>(code));
        return Reject(ErrorCode::InvalidArgument, code);
    }

    return Result<void>::Success();
}

Result<void> OverrideApply::Reject(ErrorCode error, AssetDiagnosticCode code) noexcept {
    failure_ = code;
    return Result<void>::Failure(error);
}

Result<ObjectHandle> OverrideApply::Target(ConstructionContext& transaction, uint32 address,
                                           EntryRef entry, TypeLease& lease) noexcept {
    // 0. Cooked에서 걷어 낸 추가 노드를 겨눈 항목은 진단 없이 넘긴다(13.6.4절).
    const PrefabOverrideSet& set = *plan_.set;
    if (address > set.archetypeNodes && plan_.added[address - set.archetypeNodes - 1].stripped) {
        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    // 1. 주소 → 지금 노드(원형 노드 또는 만든 추가 노드 — 없으면 고아).
    const ObjectHandle target = HandleOf(address);
    if (target.IsNull()) {
        if (auto added = AddIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, entry, address);
            !added) {
            return Result<ObjectHandle>::Failure(added.Error());
        }

        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    // 2. 타입 버전(검토 노드 — P4-D4). 대상 타입 행이 없으면 기록 뒤 노드 타입이 바뀐 것이다
    // (typeVersions는 타입별이라 노드별 기록 타입을 모른다) — 버전이 다른 것과 같이 검토다.
    auto acquired = transaction.AcquireType(target);
    if (!acquired) {
        return Result<ObjectHandle>::Failure(acquired.Error());
    }

    uint32 version = 0;
    const bool known =
        FindTypeVersion(plan_.set->typeVersions.View(), acquired.Value().Schema().id, version);
    if (!known || version != acquired.Value().Schema().version) {
        if (auto added = AddIssue(AssetDiagnosticCode::PrefabOverrideNeedsReview, entry, address);
            !added) {
            return Result<ObjectHandle>::Failure(added.Error());
        }

        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    lease = Move(acquired.Value());
    return Result<ObjectHandle>::Success(target);
}

Result<bool> OverrideApply::SpawnOwnedUnit(ConstructionContext& transaction, ObjectHandle node,
                                           Span<const Guid> path) noexcept {
    if (path[0] == entityGuidField_) {
        return Result<bool>::Success(true);
    }

    if (!(path[0] == relativeTransformField_) && !(path[0] == attachParentField_)) {
        return Result<bool>::Success(false);
    }

    // 최상위 root = 인스턴스 Actor의 root component 중 부착 부모가 없는 것(Prefab 12.6절 — 원형
    // 안 부착은 원형 안 부모라 부모가 없으면 구간 밖이다). Actor root 모음은 인스턴스마다 처음
    // 필요할 때 한 번 만든다(항목 수와 노드 수의 곱이 되지 않게).
    // 추가 노드도 본다(추가 루트 Actor의 root도 spawn이 배치한다 — P4-D10).
    if (!rootsReady_) {
        const Span<const ObjectHandle> groups[] = {nodes_, added_.View()};
        for (const Span<const ObjectHandle> group : groups) {
            for (const ObjectHandle candidate : group) {
                if (candidate.IsNull()) {
                    continue;
                }

                auto actor = transaction.Get<Actor>(candidate);
                if (!actor || actor.Value()->RootComponent().IsNull()) {
                    continue;
                }

                if (auto added = roots_.Add(actor.Value()->RootComponent()); !added) {
                    return Result<bool>::Failure(added.Error());
                }
            }
        }

        rootsReady_ = true;
    }

    if (!roots_.Contains(node)) {
        return Result<bool>::Success(false);
    }

    const PathStep step{attachParentField_};
    FieldValue parent(allocator_);
    if (auto read = PathRead(registry_, access_, PathTarget::Staged(transaction, node),
                             PropertyPath{Span<const PathStep>(&step, 1)}, parent);
        !read) {
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(parent.reference.IsNull());
}

Result<ObjectHandle> OverrideApply::ResolveReference(uint32 wire, bool, void* user) noexcept {
    auto& self = *static_cast<OverrideApply*>(user);
    const PrefabOverrideSet& set = *self.plan_.set;
    if (wire > set.addresses.Size()) {
        return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
    }

    const ObjectHandle target = self.HandleOf(wire);
    if (target.IsNull()) {
        // 사라진 노드를 가리킨다 — null로 쓰고 진단한다(3.7절). 진단은 항목이 적용된 뒤에
        // 확정한다(고아가 된 항목에는 쓰지 않은 참조의 진단을 남기지 않는다).
        if (!self.pending_.TryPushBack(wire)) {
            return Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    return Result<ObjectHandle>::Success(target);
}

Result<void> OverrideApply::ApplyValue(ConstructionContext& transaction, uint32 index) noexcept {
    const PrefabValueOverride& value = plan_.set->values[index];
    const EntryRef entry{PrefabOverrideEntryKind::Value, index};
    TypeLease lease;
    auto target = Target(transaction, value.address, entry, lease);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (target.Value().IsNull()) {
        return Result<void>::Success();
    }

    auto owned = SpawnOwnedUnit(transaction, target.Value(), value.path.View());
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    if (owned.Value()) {
        Log::Error(LogPrefabOverride,
                   "Prefab override value entry {Entry} writes a unit that spawn decides", index);
        return Reject(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid);
    }

    auto unit = MakeUnitRecord(allocator_, lease, value.path.View(), value.wireType,
                               value.payload.View(), skippedFlags_ | editorFlags_);
    if (!unit) {
        switch (unit.Error()) {
        case ErrorCode::NotFound:
            return AddIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, entry, value.address);
        case ErrorCode::TypeMismatch:
            return AddIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, entry, value.address);
        case ErrorCode::InvalidArgument:
            Log::Error(LogPrefabOverride,
                       "Prefab override value entry {Entry} path is not an override unit", index);
            return Reject(ErrorCode::InvalidArgument,
                          AssetDiagnosticCode::PrefabOverridePathInvalid);
        default:
            return Result<void>::Failure(unit.Error());
        }
    }

    if (unit.Value().skipped) {
        // EditorOnly 경로(Cooked 또는 에디터 데이터를 뺀 빌드)는 진단 없이 넘긴다(13.6.4절).
        if ((unit.Value().flags & skippedFlags_) == 0) {
            return Result<void>::Success();
        }

        // 복제 제외 필드다(P4-D10 — spawn은 생성자 값을 쓴다).
        Log::Error(LogPrefabOverride,
                   "Prefab override value entry {Entry} writes a field that spawn skips", index);
        return Reject(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid);
    }

    PartialRecordReferences references;
    references.resolve = &OverrideApply::ResolveReference;
    references.user = this;
    PartialRecordOptions options;
    options.limits = MakePrefabGraphLimits();
    options.policy.skippedFlags = skippedFlags_ | editorFlags_;
    current_ = entry;
    pending_.Clear();
    return ApplyRecordResult(ApplyPartialRecord(allocator_, transaction, target.Value(),
                                                unit.Value().record.View(), references, options),
                             entry, value.address, "value");
}

Result<void> OverrideApply::ApplyKey(ConstructionContext& transaction, uint32 index) noexcept {
    const PrefabKeyOverride& key = plan_.set->keys[index];
    const EntryRef entry{PrefabOverrideEntryKind::Key, index};
    TypeLease lease;
    auto target = Target(transaction, key.address, entry, lease);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (target.Value().IsNull()) {
        return Result<void>::Success();
    }

    // 경로 = 사슬 + 마지막 단계의 key(검증이 사슬 길이를 MaxPropertyPathSteps로 묶었다).
    PathStep steps[MaxPropertyPathSteps];
    const usize count = key.path.Size();
    for (usize step = 0; step < count; ++step) {
        steps[step] = PathStep{key.path[step]};
    }

    const PathTarget staged = PathTarget::Staged(transaction, target.Value());
    auto rejectKey = [&]() noexcept {
        Log::Error(LogPrefabOverride,
                   "Prefab override key entry {Entry} does not target a keyed set or map", index);
        return Reject(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid);
    };

    // 끝 필드를 key 단계 없이 먼저 푼다(Set·Map이 아닌 필드도 규칙 위반으로 거부한다 — key 단계를
    // 붙이면 모양 불일치 TypeMismatch가 된다).
    PathFieldChain chain;
    if (auto resolved = ResolvePathFields(registry_, access_, staged,
                                          PropertyPath{Span<const PathStep>(steps, count)}, chain);
        !resolved) {
        switch (resolved.Error()) {
        case ErrorCode::NotFound:
            // 에디터 데이터를 뺀 빌드의 EditorOnly 단계는 고아가 아니라 걷어 냄이다(13.6.4절).
            if (MissingEditorOnlyStep(lease, key.path.View())) {
                return Result<void>::Success();
            }

            return AddIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, entry, key.address);
        case ErrorCode::TypeMismatch:
            return AddIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, entry, key.address);
        default:
            return Result<void>::Failure(resolved.Error());
        }
    }

    // 단위 합법성은 값 항목(MakeUnitRecord)과 같다: 사슬 위 Event·Transient 필드, spawn이 건너뛰는
    // 플래그(경로 위 플래그의 합)는 규칙 위반이다(P4-D10).
    uint32 flags = 0;
    for (usize step = 0; step < chain.count; ++step) {
        const FieldSchema& link = *chain.fields[step];
        flags |= link.flags;
        if (IsEventField(link) || HasFlag(link.flags, FieldFlags::Transient)) {
            Log::Error(LogPrefabOverride,
                       "Prefab override key entry {Entry} targets an event or transient field",
                       index);
            return Reject(ErrorCode::InvalidArgument,
                          AssetDiagnosticCode::PrefabOverridePathInvalid);
        }
    }

    if ((flags & skippedFlags_) != 0) {
        Log::Error(LogPrefabOverride,
                   "Prefab override key entry {Entry} targets a field that spawn skips", index);
        return Reject(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid);
    }

    // Cooked의 EditorOnly 사슬은 진단 없이 넘긴다(13.6.4절).
    if ((flags & editorFlags_) != 0) {
        return Result<void>::Success();
    }

    const FieldSchema& field = *chain.fields[chain.count - 1];
    const bool set = field.value.kind == ValueKind::Set;
    const bool map = field.value.kind == ValueKind::Map && KeyedMapValueKind(field.element.kind);
    if (!set && !map) {
        return rejectKey();
    }

    steps[count - 1].selector = PathSelector::Key;
    const PathKey keys[] = {{static_cast<ValueKind>(key.keyKind), key.key.View()}};
    const PropertyPath path{Span<const PathStep>(steps, count), Span<const PathKey>(keys)};

    // 결과 분류: 경로 연산의 key 종류 불일치는 고아, 그 밖은 spawn 실패다.
    auto classify = [&](Result<void> done) noexcept -> Result<void> {
        if (done || done.Error() != ErrorCode::TypeMismatch) {
            return done;
        }

        return AddIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, entry, key.address);
    };

    if (key.removed) {
        auto erased = PathEraseKey(registry_, access_, staged, path);
        if (!erased && erased.Error() == ErrorCode::NotFound) {
            // 이미 없다 — 목적 달성(3.7절).
            return Result<void>::Success();
        }

        return classify(Move(erased));
    }

    if (set) {
        if (key.valueWireType != 0) {
            return rejectKey();
        }

        auto inserted = PathInsertKey(registry_, access_, staged, path);
        return classify(inserted ? Result<void>::Success()
                                 : Result<void>::Failure(inserted.Error()));
    }

    if (key.valueWireType == 0) {
        return rejectKey();
    }

    auto wire = detail::FieldWireType(field.element.kind, 0);
    if (!wire || wire.Value() != key.valueWireType) {
        return AddIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, entry, key.address);
    }

    FieldValue value(allocator_);
    if (auto read = ReadMapValue(field.element, key.value.View(), value); !read) {
        return read;
    }

    return classify(PathWrite(registry_, access_, staged, path, value));
}

Result<void> SpawnRequiredHooks::Report(const FieldDiagnostic& diagnostic) noexcept {
    if (diagnostic.kind == FieldDiagnosticKind::RequiredMissing) {
        Log::Error(LogPrefabOverride, "Prefab spawn left a required reference empty in node {Node}",
                   diagnostic.objectIndex);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace rocks::prefab_override_apply
