#include <Core/Diagnostics/Log.h>
#include <Core/Encoding/ByteReader.h>
#include <Object/FieldValueWire.h>
#include <Object/PathKey.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Platform/Fatal.h>
#include <ObjectSerialization/PartialRecord.h>
#include <Prefab/PrefabLimits.h>
#include <World/Actor.generated.h>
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

} // namespace

Result<void> BuildOverridePlan(const PrefabArchetype& archetype, const PrefabOverrideSet& set,
                               OverridePlan& out, AssetDiagnosticCode& rejection) noexcept {
    rejection = AssetDiagnosticCode::None;
    out.set = &set;
    out.nodes.Clear();
    out.skip.Clear();
    out.roots.Clear();
    const Span<const PrefabNodeInfo> info = archetype.NodeInfo();
    const Span<const uint32> roots = archetype.Roots();
    if (!out.nodes.TryReserve(set.archetypeNodes) || !out.roots.TryReserve(roots.Size())) {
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

    // 실효 루트: 루트는 Outer가 그래프 밖이라 직접 표지로만 지워진다.
    for (const uint32 root : roots) {
        if (out.skip.IsEmpty() || out.skip[root] == 0) {
            (void)out.roots.TryPushBack(root);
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
                             uint32 skippedFlags, Array<PrefabOverrideIssue>* issues) noexcept
    : allocator_(allocator), registry_(registry), access_(access), plan_(plan),
      skippedFlags_(skippedFlags), sink_(issues), local_(allocator), pending_(allocator),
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

Result<void> OverrideApply::AddBodyIssue(Span<const PrefabNodeInfo> nodeInfo, usize node) noexcept {
    if (node >= nodeInfo.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (bodyReported_.IsEmpty()) {
        if (auto resized = bodyReported_.TryResize(nodeInfo.Size()); !resized) {
            return resized;
        }
    }

    if (bodyReported_.Size() != nodeInfo.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (bodyReported_[node] != 0) {
        return Result<void>::Success();
    }

    PrefabOverrideIssue issue;
    issue.code = AssetDiagnosticCode::PrefabReferenceToRemovedNode;
    issue.kind = PrefabOverrideEntryKind::Removed;
    issue.entry = PrefabOverrideBodyEntry;
    issue.node = nodeInfo[node].node;
    if (!sink_->TryPushBack(issue)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    bodyReported_[node] = 1;
    return Result<void>::Success();
}

Result<void> OverrideApply::ReportBodyReferences(const WorldBodyStage& stage,
                                                 Span<const PrefabNodeInfo> nodeInfo) noexcept {
    // 원형 본문 노드 수 = 노드 정보 수다(원형 계약 — 다르면 호출자 잘못이다).
    if (stage.NodeCount() != nodeInfo.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize node = 0; node < nodeInfo.Size(); ++node) {
        auto summary = stage.NodeSummary(node);
        if (!summary) {
            return Result<void>::Failure(summary.Error());
        }

        if (summary.Value().removedReferences == 0) {
            continue;
        }

        if (auto added = AddBodyIssue(nodeInfo, node); !added) {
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
    for (uint32 index = 0; index < set.values.Size(); ++index) {
        if (auto applied = ApplyValue(transaction, nodes, index); !applied) {
            return applied;
        }
    }

    for (uint32 index = 0; index < set.keys.Size(); ++index) {
        if (auto applied = ApplyKey(transaction, nodes, index); !applied) {
            return applied;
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

    return Result<void>::Success();
}

Result<void> OverrideApply::Reject(ErrorCode error, AssetDiagnosticCode code) noexcept {
    failure_ = code;
    return Result<void>::Failure(error);
}

Result<ObjectHandle> OverrideApply::Target(ConstructionContext& transaction,
                                           Span<const ObjectHandle> nodes, uint32 address,
                                           EntryRef entry, TypeLease& lease) noexcept {
    // 1. 주소 → 지금 원형 노드(사라졌으면 고아). 추가 노드 주소는 d3까지 없다(검증이 막는다).
    const uint32 node = plan_.nodes[address - 1];
    if (node == MissingNode || nodes[node].IsNull()) {
        if (auto added = AddIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, entry, address);
            !added) {
            return Result<ObjectHandle>::Failure(added.Error());
        }

        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    // 2. 타입 버전(검토 노드 — P4-D4). 대상 타입 행이 없으면 기록 뒤 노드 타입이 바뀐 것이다
    // (typeVersions는 타입별이라 노드별 기록 타입을 모른다) — 버전이 다른 것과 같이 검토다.
    auto acquired = transaction.AcquireType(nodes[node]);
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
    return Result<ObjectHandle>::Success(nodes[node]);
}

Result<bool> OverrideApply::SpawnOwnedUnit(ConstructionContext& transaction,
                                           Span<const ObjectHandle> nodes, ObjectHandle node,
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
    if (!rootsReady_) {
        for (const ObjectHandle candidate : nodes) {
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

    const uint32 node = wire <= set.archetypeNodes ? self.plan_.nodes[wire - 1] : MissingNode;
    if (node == MissingNode || self.nodes_[node].IsNull()) {
        // 사라진 노드를 가리킨다 — null로 쓰고 진단한다(3.7절). 진단은 항목이 적용된 뒤에
        // 확정한다(고아가 된 항목에는 쓰지 않은 참조의 진단을 남기지 않는다).
        if (!self.pending_.TryPushBack(wire)) {
            return Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    return Result<ObjectHandle>::Success(self.nodes_[node]);
}

Result<void> OverrideApply::ApplyValue(ConstructionContext& transaction,
                                       Span<const ObjectHandle> nodes, uint32 index) noexcept {
    const PrefabValueOverride& value = plan_.set->values[index];
    const EntryRef entry{PrefabOverrideEntryKind::Value, index};
    TypeLease lease;
    auto target = Target(transaction, nodes, value.address, entry, lease);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (target.Value().IsNull()) {
        return Result<void>::Success();
    }

    auto owned = SpawnOwnedUnit(transaction, nodes, target.Value(), value.path.View());
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    if (owned.Value()) {
        Log::Error(LogPrefabOverride,
                   "Prefab override value entry {Entry} writes a unit that spawn decides", index);
        return Reject(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid);
    }

    auto unit = MakeUnitRecord(allocator_, lease, value.path.View(), value.wireType,
                               value.payload.View(), skippedFlags_);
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
    options.policy.skippedFlags = skippedFlags_;
    current_ = entry;
    pending_.Clear();
    auto applied = ApplyPartialRecord(allocator_, transaction, target.Value(),
                                      unit.Value().record.View(), references, options);
    if (applied) {
        for (const uint32 wire : pending_) {
            if (auto added =
                    AddIssue(AssetDiagnosticCode::PrefabReferenceToRemovedNode, entry, wire);
                !added) {
                return added;
            }
        }

        return applied;
    }

    switch (applied.Error()) {
    case ErrorCode::NotFound:
        return AddIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, entry, value.address);
    case ErrorCode::TypeMismatch:
        return AddIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, entry, value.address);
    case ErrorCode::InvalidArgument:
    case ErrorCode::Unsupported:
        Log::Error(LogPrefabOverride,
                   "Prefab override value entry {Entry} cannot be applied to its field", index);
        return Reject(applied.Error(), AssetDiagnosticCode::PrefabOverridePathInvalid);
    default:
        return applied;
    }
}

Result<void> OverrideApply::ApplyKey(ConstructionContext& transaction,
                                     Span<const ObjectHandle> nodes, uint32 index) noexcept {
    const PrefabKeyOverride& key = plan_.set->keys[index];
    const EntryRef entry{PrefabOverrideEntryKind::Key, index};
    TypeLease lease;
    auto target = Target(transaction, nodes, key.address, entry, lease);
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
