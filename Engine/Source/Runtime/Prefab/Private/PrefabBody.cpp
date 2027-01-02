#include "PrefabBodyNodes.h"
#include "PrefabRowShape.h"
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabRevision.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.generated.h>

// 프리팹 원형 본문 인코딩과 노드 정보 검증이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md
// 11.4절).
namespace rocks {

namespace {

constexpr LogCategory LogPrefab{"Prefab"};
// graph 작업량 한도의 단위당 몫이다(필드·원소·byte 하나에 드는 작업 상한 — 레벨 본문과 같다).
constexpr uint64 PrefabGraphWorkPerUnit = 8;

bool PrefabGuidLess(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

template <class T>
Result<T> PrefabFail(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
    }

    return Result<T>::Failure(error);
}

// 본문 → 중첩 참조를 거부한 까닭이다(Error 로그 문구 — 15.29.3절 4).
enum class NestedRejectReason : uint8 {
    // 거부하지 않았다.
    None,
    // Required 자리다(행은 null을 거쳐 채우므로 Required 검사를 지날 수 없다).
    Required,
    // 행 단계로 담을 수 없는 자리(Map·Set 항목, 풀리지 않음·Transient·모양 다름·되읽기 다름)다.
    Slot,
    // World 부착 구조(attachParent)다.
    Attachment
};

const char* NestedRejectReasonName(NestedRejectReason reason) noexcept {
    switch (reason) {
    case NestedRejectReason::None:
        return "none";
    case NestedRejectReason::Required:
        return "required";
    case NestedRejectReason::Slot:
        return "slot";
    case NestedRejectReason::Attachment:
        return "attachment";
    }

    return "unknown";
}

// hook이 모은 본문 → 중첩 참조 위치 하나다(판정은 인코딩 뒤 — hook 안에서는 Registry를 만지지
// 않는다).
struct NestedReference {
    uint32 objectIndex = 0;
    ObjectHandle target;
    // 경로 단계는 hook의 평평한 저장소에 있다.
    uint32 pathOffset = 0;
    uint32 pathCount = 0;
    bool weak = false;
};

// 인코딩 hook이다: 집합 밖 참조는 중첩 대상 표에 있으면 null로 쓰고 위치를 모으며, 그 밖은 모두
// 거부하고(처음 거부한 대상 타입·위치·까닭을 남긴다) SoftEntityId 값의 entity를 모은다(저장은 값을
// 바꾸지 않는다).
bool ContainsSorted(Span<const Guid> values, const Guid& value) noexcept;

// 정렬된(ObjectHandleLess) handles 안에 value가 있는지다.
bool ContainsSortedHandle(Span<const ObjectHandle> handles, ObjectHandle value) noexcept {
    usize low = 0;
    usize high = handles.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (ObjectHandleLess(handles[middle], value)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < handles.Size() && handles[low] == value;
}

class PrefabEncodeHooks final : public FieldCodecHooks {
public:
    PrefabEncodeHooks(Allocator& allocator, const PrefabNestedTargets* nested,
                      const PrefabOmittedNodes* omitted, const PrefabGraphPeers* peers) noexcept
        : entities_(allocator), nested_(nested), omitted_(omitted), peers_(peers),
          references_(allocator), steps_(allocator), cleared_(allocator) {
    }

    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo& info) noexcept override {
        // 쿠킹이 뺀 노드: weak는 null, 강한 참조는 계약 위반이다(16.37.2절 C5 4). weak는 Required일
        // 수 없으므로(MetaCompiler RMC2202) null로 써도 Required 위반이 나지 않는다.
        if (omitted_ != nullptr && ContainsSortedHandle(omitted_->handles, info.target)) {
            if (info.weak) {
                return Result<ExternalAdmission>::Success(ExternalAdmission::Null);
            }

            if (!omittedStrong_) {
                omittedStrong_ = true;
                omittedNode_ = info.objectIndex;
                omittedField_ = info.path.IsEmpty() ? Guid{} : info.path[0].fieldId;
            }

            return Result<ExternalAdmission>::Success(ExternalAdmission::Reject);
        }

        // 같은 원형 다른 그래프 노드는 graph import다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md
        // 16.38.1절 E3 — weak는 Import 정책이라 여기 오지 않는다).
        if (peers_ != nullptr && peers_->nodes->Find(info.target) != nullptr) {
            return Result<ExternalAdmission>::Success(ExternalAdmission::Import);
        }

        const PrefabNodeAddress* address =
            nested_ != nullptr ? nested_->Find(info.target) : nullptr;
        if (address == nullptr) {
            return Reject(info, NestedRejectReason::None);
        }

        // Null이면 graph가 Required null로 먼저 실패해 진단 코드가 빈다(15.29.6절).
        if (info.required) {
            return Reject(info, NestedRejectReason::Required);
        }

        // 행 단계(LevelExpandedReferenceStep)는 selector가 없다 — None·Index가 아닌 단계(Key 등)는
        // 여기서 거부하고, Index 단계로 오는 Map·Set 자리는 사후 판정의 경로 풀기가 거부한다(둘 다
        // 까닭 slot).
        for (const PathStep& step : info.path) {
            if (step.selector != PathSelector::None && step.selector != PathSelector::Index) {
                return Reject(info, NestedRejectReason::Slot);
            }
        }

        if (references_.Size() >= MaxPrefabCrossReferences) {
            overLimit_ = true;
            return Result<ExternalAdmission>::Failure(ErrorCode::CapacityExceeded);
        }

        NestedReference reference;
        reference.objectIndex = info.objectIndex;
        reference.target = info.target;
        reference.pathOffset = static_cast<uint32>(steps_.Size());
        reference.pathCount = static_cast<uint32>(info.path.Size());
        reference.weak = info.weak;
        if (auto copied = steps_.TryAppend(info.path); !copied) {
            return Result<ExternalAdmission>::Failure(copied.Error());
        }

        if (auto pushed = references_.TryPushBack(reference); !pushed) {
            return Result<ExternalAdmission>::Failure(pushed.Error());
        }

        return Result<ExternalAdmission>::Success(ExternalAdmission::Null);
    }

    Result<const void*> SubstituteStruct(const FieldCodecFrame&, TypeId type, const void*,
                                         const void* in) noexcept override {
        if (type == GeneratedType<SoftEntityId>::Id()) {
            const Guid entity = static_cast<const SoftEntityId*>(in)->entity;
            // 뺀 Actor를 가리키는 값은 빈 값으로 쓴다(16.37.2절 C5 4).
            if (omitted_ != nullptr && !(entity == Guid{}) &&
                ContainsSorted(omitted_->entities, entity)) {
                return Result<const void*>::Success(&cleared_);
            }

            if (!(entity == Guid{})) {
                if (auto pushed = entities_.TryPushBack(entity); !pushed) {
                    return Result<const void*>::Failure(pushed.Error());
                }
            }
        }

        return Result<const void*>::Success(in);
    }

    // 처음 만난 Required null 위치를 기억한다(저장이 InvalidArgument로 끝날 때 로그에 쓴다).
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        if (diagnostic.kind == FieldDiagnosticKind::RequiredMissing && !requiredMissing_) {
            requiredMissing_ = true;
            requiredNode_ = diagnostic.objectIndex;
            requiredField_ = diagnostic.field;
        }

        return Result<void>::Success();
    }

    bool Rejected() const noexcept {
        return rejected_;
    }

    bool RequiredMissing() const noexcept {
        return requiredMissing_;
    }

    uint32 RequiredNode() const noexcept {
        return requiredNode_;
    }

    Guid RequiredField() const noexcept {
        return requiredField_;
    }

    TypeId RejectedType() const noexcept {
        return rejectedType_;
    }

    // 처음 거부한 대상이 중첩 대상 표에 있었으면 그 까닭이다(None = 표 밖 대상).
    NestedRejectReason RejectedReason() const noexcept {
        return rejectedReason_;
    }

    uint32 RejectedNode() const noexcept {
        return rejectedNode_;
    }

    Guid RejectedField() const noexcept {
        return rejectedField_;
    }

    bool OverLimit() const noexcept {
        return overLimit_;
    }

    // 뺀 노드를 강하게 가리킨 첫 자리다(OmittedStrong이 참일 때만 뜻이 있다).
    bool OmittedStrong() const noexcept {
        return omittedStrong_;
    }

    uint32 OmittedNode() const noexcept {
        return omittedNode_;
    }

    Guid OmittedField() const noexcept {
        return omittedField_;
    }

    Array<Guid>& Entities() noexcept {
        return entities_;
    }

    Span<const NestedReference> References() const noexcept {
        return references_.View();
    }

    Span<const PathStep> PathOf(const NestedReference& reference) const noexcept {
        return Span<const PathStep>(steps_.Data() + reference.pathOffset, reference.pathCount);
    }

private:
    Result<ExternalAdmission> Reject(const ExternalReferenceInfo& info,
                                     NestedRejectReason reason) noexcept {
        if (!rejected_) {
            rejected_ = true;
            rejectedType_ = info.targetType;
            rejectedReason_ = reason;
            rejectedNode_ = info.objectIndex;
            rejectedField_ = info.path.IsEmpty() ? Guid{} : info.path[0].fieldId;
        }

        return Result<ExternalAdmission>::Success(ExternalAdmission::Reject);
    }

    Array<Guid> entities_;
    const PrefabNestedTargets* nested_ = nullptr;
    const PrefabOmittedNodes* omitted_ = nullptr;
    const PrefabGraphPeers* peers_ = nullptr;
    Array<NestedReference> references_;
    Array<PathStep> steps_;
    // 뺀 Actor를 가리키던 SoftEntityId 자리에 쓰는 빈 값이다.
    SoftEntityId cleared_;
    bool omittedStrong_ = false;
    uint32 omittedNode_ = 0;
    Guid omittedField_{};
    bool rejected_ = false;
    TypeId rejectedType_{};
    NestedRejectReason rejectedReason_ = NestedRejectReason::None;
    uint32 rejectedNode_ = 0;
    Guid rejectedField_{};
    bool overLimit_ = false;
    bool requiredMissing_ = false;
    uint32 requiredNode_ = 0;
    Guid requiredField_{};
};

// 정렬된 values 안에 value가 있는지다.
bool ContainsSorted(Span<const Guid> values, const Guid& value) noexcept {
    usize low = 0;
    usize high = values.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (PrefabGuidLess(values[middle], value)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < values.Size() && values[low] == value;
}

// 정렬된 values에 0이나 이웃 중복이 있는지다.
bool HasZeroOrDuplicate(Span<const Guid> values) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index] == Guid{} || (index != 0 && values[index - 1] == values[index])) {
            return true;
        }
    }

    return false;
}

// root 하나다(입력 검사 뒤 정렬용).
struct PrefabRoot {
    ObjectHandle handle;
    Guid entity;
};

bool HandleLess(const ObjectHandle& left, const ObjectHandle& right) noexcept {
    return left.slot != right.slot ? left.slot < right.slot : left.generation < right.generation;
}

// Actor의 entityGuid다.
Result<Guid> ReadEntityGuid(ObjectRegistry& objects, const ObjectAccessContext& access,
                            ObjectHandle actor) noexcept {
    auto resolved = objects.Resolve<Actor>(access, actor);
    if (!resolved) {
        return Result<Guid>::Failure(resolved.Error());
    }

    auto pointer = resolved.Value().Get();
    if (!pointer) {
        return Result<Guid>::Failure(pointer.Error());
    }

    return Result<Guid>::Success(pointer.Value()->GetEntityGuid());
}

// roots를 검사하고 NodeGuid(entityGuid) 순으로 정렬해 out에 담는다(11.4절 입력 검사 순서). 범주마다
// roots 전체를 본 뒤 다음 범주로 간다(결과가 roots 순서와 무관하다).
Result<void> CheckRoots(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                        const ObjectAccessContext& access, Span<const ObjectHandle> roots,
                        Array<PrefabRoot>& out, AssetDiagnostic* failure) noexcept {
    if (roots.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const ObjectHandle root : roots) {
        if (root.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 다른 Registry가 낸 handle이다(handle의 registry 칸 — 이 Registry로는 slot을 볼 수 없다).
    for (const ObjectHandle root : roots) {
        if (root.registry != objects.HandleDomain()) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }
    }

    Array<TypeLease> leases(allocator);
    if (auto reserved = leases.TryReserve(roots.Size()); !reserved) {
        return reserved;
    }

    // stale(파괴·회수된 객체)은 InvalidArgument다. 접근 오류(Busy·ShuttingDown 등)는 그대로
    // 돌려준다.
    for (const ObjectHandle root : roots) {
        auto lease = objects.AcquireType(access, root);
        if (!lease) {
            const ErrorCode error = lease.Error();
            const bool stale = error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed ||
                               error == ErrorCode::InvalidArgument;
            return Result<void>::Failure(stale ? ErrorCode::InvalidArgument : error);
        }

        (void)leases.TryPushBack(Move(lease.Value()));
    }

    // roots가 노드 한도보다 많으면 중복 검사(정렬) 전에 끝낸다.
    if (roots.Size() > MaxPrefabNodes) {
        return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabNodeLimit,
                                ErrorCode::CapacityExceeded);
    }

    {
        Array<ObjectHandle> ordered(allocator);
        if (auto copied = ordered.TryAppend(roots); !copied) {
            return copied;
        }

        algo::Sort(ordered.View(), &HandleLess);
        for (usize index = 1; index < ordered.Size(); ++index) {
            if (ordered[index - 1] == ordered[index]) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    for (const TypeLease& lease : leases) {
        auto actor = types.IsA(lease.Schema().id, GeneratedType<Actor>::Id());
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        if (!actor.Value()) {
            return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabUnsaveableNode,
                                    ErrorCode::TypeMismatch);
        }
    }

    for (const ObjectHandle root : roots) {
        auto outer = objects.GetOuter(access, root);
        if (!outer) {
            return Result<void>::Failure(outer.Error());
        }

        if (!outer.Value().IsNull()) {
            return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabUnsaveableNode,
                                    ErrorCode::InvalidArgument);
        }
    }

    if (auto reserved = out.TryReserve(roots.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle root : roots) {
        auto entity = ReadEntityGuid(objects, access, root);
        if (!entity) {
            return Result<void>::Failure(entity.Error());
        }

        if (entity.Value() == Guid{}) {
            return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabDuplicateNodeGuid,
                                    ErrorCode::InvalidArgument);
        }

        (void)out.TryPushBack(PrefabRoot{root, entity.Value()});
    }

    algo::Sort(out.View(), [](const PrefabRoot& left, const PrefabRoot& right) noexcept {
        return PrefabGuidLess(left.entity, right.entity);
    });
    // 같은 entityGuid의 root 둘은 정렬 순서가 정해지지 않는다 — graph 전에 끝낸다.
    for (usize index = 1; index < out.Size(); ++index) {
        if (out[index - 1].entity == out[index].entity) {
            return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabDuplicateNodeGuid,
                                    ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

// 노드 하나가 저장할 수 없는 노드인지 보고(Transient·Deprecated 클래스, Level 파생 — 11.4절,
// LevelScript 파생 — Docs/Design/LevelScript 11.8절 LD11, Runtime 출처 — 14.4절) Actor인지
// 돌려준다.
Result<bool> CheckSaveable(ObjectRegistry& objects, TypeRegistry& types,
                           const ObjectAccessContext& access, ObjectHandle node,
                           AssetDiagnostic* failure) noexcept {
    auto lease = objects.AcquireType(access, node);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    const TypeSchema& schema = lease.Value().Schema();
    auto level = types.IsA(schema.id, GeneratedType<Level>::Id());
    if (!level) {
        return Result<bool>::Failure(level.Error());
    }

    auto levelScript = types.IsA(schema.id, GeneratedType<LevelScript>::Id());
    if (!levelScript) {
        return Result<bool>::Failure(levelScript.Error());
    }

    auto unsaveable = IsUnsaveableObject(objects, access, node, lease.Value());
    if (!unsaveable) {
        return Result<bool>::Failure(unsaveable.Error());
    }

    if (unsaveable.Value() || level.Value() || levelScript.Value()) {
        Log::Error(LogPrefab, "Prefab node of type {Type} cannot be saved in a prefab archetype",
                   schema.id);
        return PrefabFail<bool>(failure, AssetDiagnosticCode::PrefabUnsaveableNode,
                                ErrorCode::Unsupported);
    }

    return types.IsA(schema.id, GeneratedType<Actor>::Id());
}

// 선언 subobject 항목의 소유 노드 번호다(outer - 1). 소유 노드가 없거나 앞 노드가 아니면 false다
// (ReadGraphNodeTable이 이미 거부한다 — 범위 밖 읽기 방어).
bool OwnerIndex(const GraphNodeTableEntry& entry, usize index, usize& owner) noexcept {
    if (entry.outer == 0 || entry.outer > index) {
        return false;
    }

    owner = entry.outer - 1;
    return true;
}

// 노드 집합 인코딩의 공통 본체 결과다(노드 순서 = 집합 순서).
struct EncodedNodes {
    explicit EncodedNodes(Allocator& allocator) noexcept
        : encoded(allocator), table(allocator), actors(allocator), entities(allocator),
          rows(allocator) {
    }

    WorldBodyEncodeResult encoded;
    Array<GraphNodeTableEntry> table;
    // 노드마다 Actor인지와 그 entityGuid(Actor가 아니면 0)다.
    Array<bool> actors;
    Array<Guid> entities;
    // 본문 → 중첩 참조 행((referrer, path) 순 — 중첩 대상 표가 있을 때만)이다.
    Array<PrefabCrossReference> rows;
};

// SceneComponent attachParent 필드 ID다(행으로 되살리지 않는 맨 위 필드 — 14.8절과 같다).
Guid FindAttachParentFieldId() noexcept {
    for (const FieldSchema& field : GeneratedType<SceneComponent>::Schema().fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == "attachParent") {
            return field.id;
        }
    }

    platform::Fatal("Prefab body: reflected field missing from generated schema");
}

// 생성 스키마는 바뀌지 않아 한 번만 찾는다(자리마다 부르는 행 판정이 쓴다).
Guid AttachParentFieldId() noexcept {
    static const Guid field = FindAttachParentFieldId();
    return field;
}

// 자리 모양 판정이다(값 읽기 대조 전 — IsPrefabCrossReferenceSlot과 저장이 같이 쓴다): 맨 위
// 필드가 attachParent면 Attachment, 경로가 풀리지 않거나 Transient·Required 필드를 지나거나 행
// 자리 모양이 아니거나 weak 여부가 다르면 Slot이다. 할당 실패만 오류다.
Result<NestedRejectReason> JudgeCrossReferenceShape(ObjectRegistry& objects,
                                                    const ObjectAccessContext& access,
                                                    ObjectHandle owner, Span<const PathStep> path,
                                                    bool weak, const Guid& attachParent) noexcept {
    using Out = NestedRejectReason;
    if (path.IsEmpty() || path.Size() > MaxPropertyPathSteps) {
        return Result<Out>::Success(NestedRejectReason::Slot);
    }

    if (path[0].fieldId == attachParent) {
        return Result<Out>::Success(NestedRejectReason::Attachment);
    }

    PathFieldChain chain;
    if (auto resolved = ResolvePathFields(objects, access, owner, PropertyPath{path}, chain);
        !resolved) {
        if (resolved.Error() == ErrorCode::OutOfMemory) {
            return Result<Out>::Failure(resolved.Error());
        }

        return Result<Out>::Success(NestedRejectReason::Slot);
    }

    uint32 flags = 0;
    for (usize step = 0; step < chain.count; ++step) {
        flags |= chain.fields[step]->flags;
    }

    if (HasFlag(flags, FieldFlags::Required)) {
        return Result<Out>::Success(NestedRejectReason::Required);
    }

    const ExpandRowSlot slot = ExpandClassifyPath(chain, path);
    if (HasFlag(flags, FieldFlags::Transient) || slot == ExpandRowSlot::Mismatch ||
        (slot == ExpandRowSlot::Weak) != weak) {
        return Result<Out>::Success(NestedRejectReason::Slot);
    }

    return Result<Out>::Success(NestedRejectReason::None);
}

// 모은 위치 하나를 행으로 다시 쓸 수 있는지 본다(15.29.3절 4 — 펼치기 행 채우기가 같은 자리에
// 같은 대상을 되쓸 수 있어야 한다). 할당 실패만 오류다.
Result<NestedRejectReason>
JudgeNestedReference(ObjectRegistry& objects, const ObjectAccessContext& access, ObjectHandle owner,
                     const NestedReference& reference, Span<const PathStep> path,
                     const Guid& attachParent, Allocator& allocator) noexcept {
    using Out = NestedRejectReason;
    auto shape =
        JudgeCrossReferenceShape(objects, access, owner, path, reference.weak, attachParent);
    if (!shape || shape.Value() != NestedRejectReason::None) {
        return shape;
    }

    const bool weak = reference.weak;

    FieldValue value(allocator);
    if (auto read = PathRead(objects, access, owner, PropertyPath{path}, value); !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return Result<Out>::Failure(read.Error());
        }

        return Result<Out>::Success(NestedRejectReason::Slot);
    }

    const ValueKind expected = weak ? ValueKind::WeakObjectReference : ValueKind::ObjectReference;
    if (value.kind != expected || value.reference != reference.target) {
        return Result<Out>::Success(NestedRejectReason::Slot);
    }

    if (weak) {
        if (auto restorable = PathCheckRestoreWeakReference(objects, access, owner,
                                                            PropertyPath{path}, reference.target);
            !restorable) {
            if (restorable.Error() == ErrorCode::OutOfMemory) {
                return Result<Out>::Failure(restorable.Error());
            }

            return Result<Out>::Success(NestedRejectReason::Slot);
        }
    }

    return Result<Out>::Success(NestedRejectReason::None);
}

// hook이 모은 위치를 판정해 행을 만들고 (referrer, path) 순으로 out에 둔다(15.29.3절 4).
Result<void> BuildNestedRows(Allocator& allocator, ObjectRegistry& objects,
                             const ObjectAccessContext& access, Span<const ObjectHandle> nodes,
                             const PrefabNestedTargets& nested, const PrefabEncodeHooks& hooks,
                             Array<PrefabCrossReference>& out, AssetDiagnostic* failure) noexcept {
    const Span<const NestedReference> references = hooks.References();
    if (references.IsEmpty()) {
        return Result<void>::Success();
    }

    const Guid attachParent = AttachParentFieldId();
    Array<PrefabCrossReference> rows(allocator);
    if (!rows.TryReserve(references.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const NestedReference& reference : references) {
        const Span<const PathStep> path = hooks.PathOf(reference);
        const PrefabNodeAddress* address = nested.Find(reference.target);
        if (address == nullptr || path.IsEmpty() || reference.objectIndex >= nodes.Size()) {
            platform::Fatal("Prefab body: collected nested reference lost its table entry");
        }

        PrefabCrossReference row(out.GetAllocator());
        row.referrer = reference.objectIndex;
        if (!row.path.TryReserve(path.Size()) ||
            !row.target.instancePath.TryAppend(address->instancePath.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const PathStep& step : path) {
            LevelExpandedReferenceStep saved;
            saved.field = step.fieldId;
            saved.indexed = step.selector == PathSelector::Index;
            saved.index = saved.indexed ? step.index : 0;
            (void)row.path.TryPushBack(saved);
        }

        row.target.node = address->node;
        auto reason = JudgeNestedReference(objects, access, nodes[reference.objectIndex], reference,
                                           path, attachParent, allocator);
        if (!reason) {
            return Result<void>::Failure(reason.Error());
        }

        if (reason.Value() != NestedRejectReason::None) {
            Log::Error(LogPrefab,
                       "Prefab body node {Index} field {Field} references a nested prefab object "
                       "through a slot a cross reference cannot restore ({Reason})",
                       reference.objectIndex, path[0].fieldId,
                       NestedRejectReasonName(reason.Value()));
            return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabExternalReference,
                                    ErrorCode::InvalidArgument);
        }

        if (address->instancePath.Size() > MaxPrefabNestingDepth) {
            Log::Error(LogPrefab,
                       "Prefab body node {Index} field {Field} references a nested prefab object "
                       "{Depth} instances deep; the nesting limit is {Limit}",
                       reference.objectIndex, path[0].fieldId, address->instancePath.Size(),
                       MaxPrefabNestingDepth);
            return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabDepthExceeded,
                                    ErrorCode::CapacityExceeded);
        }

        (void)rows.TryPushBack(Move(row));
    }

    // 행을 옮기지 않고 번호로 정렬한다.
    Array<uint32> order(allocator);
    if (!order.TryReserve(rows.Size()) || !out.TryReserve(rows.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < rows.Size(); ++index) {
        (void)order.TryPushBack(static_cast<uint32>(index));
    }

    algo::Sort(order.View(), [&rows](uint32 left, uint32 right) noexcept {
        return CompareCrossReference(rows[left], rows[right]) < 0;
    });
    for (const uint32 index : order) {
        (void)out.TryPushBack(Move(rows[index]));
    }

    return Result<void>::Success();
}

// nodes(Outer가 앞)를 그 순서 그대로 인코딩한다: 노드 수 한도, 저장 가능 검사, 집합 밖 참조 거부
// (PrefabExternalReference — 중첩 대상 표에 있으면 행), 집합 안 Actor entity(와 표의 Entity)가
// 아닌 SoftEntityId 거부, NodeTable 읽기. EncodePrefabBody와 EncodePrefabNodes가 함께 쓴다
// (Docs/Design/Prefab 15.16절·15.29.3절).
Result<void> EncodeNodesCore(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                             const ObjectAccessContext& access,
                             ClassDefaultsConfiguration configuration,
                             Span<const ObjectHandle> nodes, WorldBodyRewrite rewrite,
                             const PrefabNestedTargets* nested, EncodedNodes& out,
                             AssetDiagnostic* failure, const PrefabOmittedNodes* omitted = nullptr,
                             const PrefabGraphPeers* peers = nullptr, StringView profileId = {},
                             bool packStructArrays = true, bool allowEmptyRequired = false,
                             bool trustSoftEntities = false) noexcept {
    if (nodes.Size() > MaxPrefabNodes) {
        return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabNodeLimit,
                                ErrorCode::CapacityExceeded);
    }

    // Actor 노드(root와 그 밖 — World에는 Actor 아래 Actor가 없지만 정책 없는 Registry에는 있다)의
    // entityGuid를 모은다.
    if (!out.entities.TryResize(nodes.Size()) || !out.actors.TryResize(nodes.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<Guid> own(allocator);
    for (usize index = 0; index < nodes.Size(); ++index) {
        auto actor = CheckSaveable(objects, types, access, nodes[index], failure);
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        out.actors[index] = actor.Value();
        if (!actor.Value()) {
            continue;
        }

        auto entity = ReadEntityGuid(objects, access, nodes[index]);
        if (!entity) {
            return Result<void>::Failure(entity.Error());
        }

        out.entities[index] = entity.Value();
        if (!(entity.Value() == Guid{}) && !own.TryPushBack(entity.Value())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    algo::Sort(own.View(), &PrefabGuidLess);

    PrefabEncodeHooks hooks(allocator, nested, omitted, peers);
    WorldBodyEncodeOptions options;
    options.configuration = configuration;
    options.limits = MakePrefabGraphLimits();
    options.nodes = WorldBodyNodePolicy::Fixed;
    // 여러 그래프면 집합 밖 weak 값도 import다(16.38.1절 E4 — 그래프 하나는 지금처럼 0으로 쓴다).
    options.weakExternals =
        peers != nullptr ? GraphWeakExternalPolicy::Import : GraphWeakExternalPolicy::Default;
    // 집합 밖 저장 불가 대상도 Admit에서 거부되게 한다(기본 Exclude는 묻기 전에 null로 쓴다).
    options.unsaveable = UnsaveablePolicy::Keep;
    options.rewrite = rewrite;
    options.hooks = &hooks;
    options.profileId = profileId;
    options.packStructArrays = packStructArrays;
    options.rejectMissingRequired = !allowEmptyRequired;
    if (auto made = EncodeWorldBody(allocator, objects, types, access, nodes, options, out.encoded);
        !made) {
        if (hooks.OmittedStrong()) {
            Log::Error(LogPrefab,
                       "Prefab body node {Index} field {Field} strongly references an editor-only "
                       "object the cook removes; cook validation should have rejected it",
                       hooks.OmittedNode(), hooks.OmittedField());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (hooks.OverLimit()) {
            Log::Error(LogPrefab,
                       "Prefab body has more than {Limit} references to nested prefab objects",
                       MaxPrefabCrossReferences);
            return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabCrossReferenceLimit,
                                    ErrorCode::CapacityExceeded);
        }

        if (hooks.Rejected()) {
            if (hooks.RejectedReason() != NestedRejectReason::None) {
                Log::Error(LogPrefab,
                           "Prefab body node {Index} field {Field} references a nested prefab "
                           "object through a slot a cross reference cannot restore ({Reason})",
                           hooks.RejectedNode(), hooks.RejectedField(),
                           NestedRejectReasonName(hooks.RejectedReason()));
            } else {
                Log::Error(LogPrefab,
                           "Prefab archetype references an object of type {Type} outside the "
                           "archetype; world references outside a prefab are not saved",
                           hooks.RejectedType());
            }

            return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabExternalReference,
                                    made.Error());
        }

        if (hooks.RequiredMissing() && made.Error() == ErrorCode::InvalidArgument) {
            Log::Error(LogPrefab,
                       "Prefab body node {Index} has an empty required field {Field}; a prefab "
                       "body cannot be saved with a required value missing",
                       hooks.RequiredNode(), hooks.RequiredField());
        }

        return made;
    }

    // SoftEntityId 값은 집합 안 Actor의 entity와 중첩 대상 표의 Entity만 가리킨다(이미 저장한
    // 본문을 다시 인코딩하면 표가 검사를 건너뛰게 한다).
    const bool trusted = trustSoftEntities || (nested != nullptr && nested->TrustsSoftEntities());
    const Span<const Guid> softEntities =
        trusted ? Span<const Guid>() : Span<const Guid>(hooks.Entities().View());
    for (const Guid& entity : softEntities) {
        if (!ContainsSorted(own.View(), entity) &&
            !(nested != nullptr && nested->HasEntity(entity)) &&
            !(peers != nullptr && ContainsSorted(peers->actorEntities, entity))) {
            Log::Error(LogPrefab,
                       "Prefab archetype has a soft entity reference to {Entity} outside the "
                       "archetype; world references outside a prefab are not saved",
                       entity);
            return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabExternalReference,
                                    ErrorCode::InvalidArgument);
        }
    }

    // 본문 NodeTable(노드 순서 = 집합 순서)이다.
    if (auto read = ReadGraphNodeTable(allocator, out.encoded.bytes.View(), MakePrefabGraphLimits(),
                                       out.table);
        !read) {
        return read;
    }

    if (out.table.Size() != nodes.Size()) {
        Log::Error(LogPrefab, "Prefab body node count {Count} differs from the node set {Set}",
                   out.table.Size(), nodes.Size());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (nested == nullptr) {
        return Result<void>::Success();
    }

    return BuildNestedRows(allocator, objects, access, nodes, *nested, hooks, out.rows, failure);
}

void MoveEncoded(EncodedNodes& encoded, Array<PrefabNodeInfo>&& nodeInfo,
                 PrefabBodyEncodeResult& out) noexcept {
    out.bytes = Move(encoded.encoded.bytes);
    out.nodeInfo = Move(nodeInfo);
    out.description = Move(encoded.encoded.description);
    out.softUses = Move(encoded.encoded.softUses);
    out.classUses = Move(encoded.encoded.classUses);
    out.crossReferences = Move(encoded.rows);
}

// EncodePrefabBody 본체다(out은 비어 있다 — 성공하면 채운다).
Result<void> EncodePrefabBodyImpl(Allocator& allocator, ObjectRegistry& objects,
                                  TypeRegistry& types, const ObjectAccessContext& access,
                                  Span<const ObjectHandle> roots, const PrefabNodeGuids& guids,
                                  PrefabBodyEncodeResult& out, AssetDiagnostic* failure,
                                  WorldBodyRewrite rewrite, const PrefabNestedTargets* nested,
                                  bool packStructArrays) noexcept {
    Array<PrefabRoot> sorted(allocator);
    if (auto checked = CheckRoots(allocator, objects, types, access, roots, sorted, failure);
        !checked) {
        return checked;
    }

    // 노드 집합: root마다 그 자신, 그다음 DepthFirst Inner(노드 순서).
    Array<ObjectHandle> nodes(allocator);
    for (const PrefabRoot& root : sorted) {
        if (!nodes.TryPushBack(root.handle)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto collected =
                objects.CollectInners(access, root.handle, InnerOrder::DepthFirst, nodes);
            !collected) {
            return collected;
        }

        if (nodes.Size() > MaxPrefabNodes) {
            return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabNodeLimit,
                                    ErrorCode::CapacityExceeded);
        }
    }

    EncodedNodes encoded(allocator);
    if (auto made = EncodeNodesCore(
            allocator, objects, types, access, ClassDefaultsConfiguration::Editor, nodes.View(),
            rewrite, nested, encoded, failure, nullptr, nullptr, {}, packStructArrays);
        !made) {
        return made;
    }

    // 노드 정보: NodeTable의 종류·SubobjectGuid와 NodeGuid(Actor는 entityGuid, 선언 subobject는
    // 소유 노드에서 파생, 나머지는 콜백). 선언 subobject 종류는 인코딩이 정하므로 뒤에 만든다.
    const Array<GraphNodeTableEntry>& table = encoded.table;
    Array<PrefabNodeInfo> nodeInfo(allocator);
    if (!nodeInfo.TryReserve(table.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < table.Size(); ++index) {
        const GraphNodeTableEntry& entry = table[index];
        PrefabNodeInfo info;
        if (entry.kind == GraphNodeKindDeclaredSubobject) {
            usize owner = 0;
            if (!OwnerIndex(entry, index, owner)) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            info.kind = PrefabNodeKind::ClassSubobject;
            info.subobject = entry.subobject;
            info.node = PrefabSubobjectNodeGuid(nodeInfo[owner].node, entry.subobject);
        } else if (encoded.actors[index]) {
            // entityGuid 0인 Actor는 뒤 0 검사가 PrefabDuplicateNodeGuid로 끝낸다.
            info.node = encoded.entities[index];
        } else {
            if (guids.nodeGuid == nullptr) {
                Log::Error(LogPrefab,
                           "Prefab body node {Index} is neither an actor nor a class subobject and "
                           "no NodeGuid source was given; pass PrefabNodeGuids for added nodes",
                           index);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto guid = guids.nodeGuid(nodes[index], guids.user);
            if (!guid) {
                // 부르는 쪽 출처의 실패라 여기서 남긴다(어느 노드인지 알리는 곳이 여기뿐이다).
                Log::Error(LogPrefab,
                           "Prefab body node {Index} got no NodeGuid from the caller's source: "
                           "{Error}",
                           index, ErrorCodeName(guid.Error()));
                return Result<void>::Failure(guid.Error());
            }

            info.node = guid.Value();
        }

        (void)nodeInfo.TryPushBack(info);
    }

    Array<Guid> all(allocator);
    if (!all.TryReserve(nodeInfo.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PrefabNodeInfo& info : nodeInfo) {
        (void)all.TryPushBack(info.node);
    }

    algo::Sort(all.View(), &PrefabGuidLess);
    if (HasZeroOrDuplicate(all.View())) {
        return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabDuplicateNodeGuid,
                                ErrorCode::InvalidArgument);
    }

    MoveEncoded(encoded, Move(nodeInfo), out);
    out.nodes = Move(nodes);
    return Result<void>::Success();
}

// EncodePrefabNodes 본체다(out은 비어 있다 — 성공하면 채운다).
Result<void>
EncodePrefabNodesImpl(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                      const ObjectAccessContext& access, ClassDefaultsConfiguration configuration,
                      Span<const ObjectHandle> nodes, Span<const PrefabNodeInfo> nodeInfo,
                      Span<const Guid> nodeEntities, PrefabBodyEncodeResult& out,
                      AssetDiagnostic* failure, const PrefabOmittedNodes* omitted,
                      const PrefabGraphPeers* peers = nullptr,
                      Array<GraphExternal>* externals = nullptr, StringView profileId = {},
                      bool allowEmptyRequired = false) noexcept {
    if (nodeInfo.Size() != nodes.Size() || nodeEntities.Size() != nodes.Size()) {
        Log::Error(LogPrefab,
                   "Prefab body encode was given {Info} node info entries and {Entities} node "
                   "entities for {Nodes} nodes",
                   nodeInfo.Size(), nodeEntities.Size(), nodes.Size());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EncodedNodes encoded(allocator);
    if (auto made =
            EncodeNodesCore(allocator, objects, types, access, configuration, nodes, {}, nullptr,
                            encoded, failure, omitted, peers, profileId, true, allowEmptyRequired);
        !made) {
        return made;
    }

    // Actor entityGuid는 그 노드의 주소 Entity다(펼친 본문의 SoftEntityId가 가리키는 값 — 어긋나면
    // spawn이 Entity를 잘못 유도한다).
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (encoded.actors[index] && !(encoded.entities[index] == nodeEntities[index])) {
            Log::Error(LogPrefab,
                       "Prefab body node {Index} is an actor whose entity id {Entity} differs from "
                       "its address entity {Expected}",
                       index, encoded.entities[index], nodeEntities[index]);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // NodeTable 대조: 종류와 SubobjectGuid가 호출자의 노드 정보와 같아야 한다.
    for (usize index = 0; index < nodeInfo.Size(); ++index) {
        const GraphNodeTableEntry& entry = encoded.table[index];
        const bool declared = entry.kind == GraphNodeKindDeclaredSubobject;
        const bool expected = nodeInfo[index].kind == PrefabNodeKind::ClassSubobject;
        if (declared != expected || (declared && !(entry.subobject == nodeInfo[index].subobject))) {
            Log::Error(LogPrefab,
                       "Prefab body node {Index} encoded as a {Kind} node, which differs from the "
                       "given node info",
                       index, declared ? "class subobject" : "object");
            return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                    ErrorCode::InvalidArgument);
        }
    }

    Array<PrefabNodeInfo> copied(allocator);
    if (!copied.TryAppend(nodeInfo)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (externals != nullptr) {
        *externals = Move(encoded.encoded.externals);
    }

    MoveEncoded(encoded, Move(copied), out);
    return Result<void>::Success();
}

// 원형 전체 Actor 노드의 entityGuid를 모은다(GuidLess 순 — 다른 그래프 Actor를 가리키는
// SoftEntityId 허용, 16.38.1절 E3).
Result<void> CollectGraphActorEntities(ObjectRegistry& objects, TypeRegistry& types,
                                       const ObjectAccessContext& access,
                                       Span<const ObjectHandle> nodes, Array<Guid>& out,
                                       AssetDiagnostic* failure) noexcept {
    for (const ObjectHandle node : nodes) {
        auto actor = CheckSaveable(objects, types, access, node, failure);
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        if (!actor.Value()) {
            continue;
        }

        auto entity = ReadEntityGuid(objects, access, node);
        if (!entity) {
            return Result<void>::Failure(entity.Error());
        }

        if (!(entity.Value() == Guid{}) && !out.TryPushBack(entity.Value())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    algo::Sort(out.View(), &PrefabGuidLess);
    return Result<void>::Success();
}

// TypeId 순·중복 없는 more를 같은 꼴인 out에 합친다. 오류: 할당 실패(out은 그대로다).
Result<void> MergeClassUses(Span<const TypeId> more, Array<TypeId>& out) noexcept {
    if (more.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<TypeId> merged(out.GetAllocator());
    if (auto reserved = merged.TryReserve(out.Size() + more.Size()); !reserved) {
        return reserved;
    }

    usize left = 0;
    usize right = 0;
    while (left < out.Size() || right < more.Size()) {
        const bool takeLeft =
            right == more.Size() || (left < out.Size() && !GuidLess(more[right], out[left]));
        const TypeId type = takeLeft ? out[left] : more[right];
        right += right < more.Size() && more[right] == type ? 1 : 0;
        left += left < out.Size() && out[left] == type ? 1 : 0;
        (void)merged.TryPushBack(type);
    }

    out = Move(merged);
    return Result<void>::Success();
}

// EncodePrefabGraphs 본체다(out은 비어 있다).
Result<void> EncodePrefabGraphsImpl(
    Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
    const ObjectAccessContext& access, ClassDefaultsConfiguration configuration,
    Span<const ObjectHandle> nodes, Span<const PrefabNodeInfo> nodeInfo,
    Span<const Guid> nodeEntities, Span<const uint32> graphStarts, Array<PrefabArchetypeGraph>& out,
    AssetDiagnostic* failure, const PrefabOmittedNodes* omitted, Array<WorldBodySoftUse>* softUses,
    Array<TypeId>* classUses, StringView profileId, bool allowEmptyRequired) noexcept {
    bool shaped = !graphStarts.IsEmpty() && graphStarts[0] == 0 &&
                  graphStarts.Size() <= MaxPrefabGraphs && nodeInfo.Size() == nodes.Size() &&
                  nodeEntities.Size() == nodes.Size();
    for (usize graph = 0; shaped && graph < graphStarts.Size(); ++graph) {
        const uint32 end = graph + 1 < graphStarts.Size() ? graphStarts[graph + 1]
                                                          : static_cast<uint32>(nodes.Size());
        shaped = graphStarts[graph] < end && end <= nodes.Size();
    }

    if (!shaped) {
        Log::Error(LogPrefab,
                   "Prefab graph encode was given {Graphs} graph starts, {Info} node info entries "
                   "and {Entities} node entities for {Nodes} nodes; the graph ranges must start at "
                   "0, grow and stay in range",
                   graphStarts.Size(), nodeInfo.Size(), nodeEntities.Size(), nodes.Size());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!out.TryReserve(graphStarts.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 그래프마다 Soft 쓰임과 고른 클래스를 합친다(쿠킹 — 16.38.1절 E7).
    auto collect = [&](const PrefabBodyEncodeResult& encoded) noexcept {
        if (classUses != nullptr) {
            if (auto merged = MergeClassUses(encoded.classUses.View(), *classUses); !merged) {
                return merged;
            }
        }

        return softUses != nullptr ? MergeWorldBodySoftUses(encoded.softUses.View(), *softUses)
                                   : Result<void>::Success();
    };
    auto push = [&](PrefabBodyEncodeResult& encoded, uint32 first, uint32 count) noexcept {
        PrefabArchetypeGraph graph(allocator);
        graph.body = Move(encoded.bytes);
        graph.firstNode = first;
        graph.nodeCount = count;
        graph.types = Move(encoded.description.types);
        graph.subobjects = Move(encoded.description.subobjects);
        (void)out.TryPushBack(Move(graph));
    };
    // 그래프 하나는 지금 인코딩과 같은 byte다(import 없음 — 16.38.1절 E2).
    if (graphStarts.Size() == 1) {
        PrefabBodyEncodeResult encoded(allocator);
        if (auto made = EncodePrefabNodesImpl(
                allocator, objects, types, access, configuration, nodes, nodeInfo, nodeEntities,
                encoded, failure, omitted, nullptr, nullptr, profileId, allowEmptyRequired);
            !made) {
            return made;
        }

        if (auto collected = collect(encoded); !collected) {
            return collected;
        }

        push(encoded, 0, static_cast<uint32>(nodes.Size()));
        return Result<void>::Success();
    }

    HashMap<ObjectHandle, uint32> index(allocator);
    if (!index.Reserve(nodes.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize node = 0; node < nodes.Size(); ++node) {
        auto inserted = index.Insert(nodes[node], static_cast<uint32>(node));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            Log::Error(LogPrefab, "Prefab graph encode was given node {Index} twice", node);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Array<Guid> actorEntities(allocator);
    if (auto collected =
            CollectGraphActorEntities(objects, types, access, nodes, actorEntities, failure);
        !collected) {
        return collected;
    }

    const PrefabGraphPeers peers{&index, actorEntities.View()};
    for (usize graph = 0; graph < graphStarts.Size(); ++graph) {
        const uint32 first = graphStarts[graph];
        const uint32 end = graph + 1 < graphStarts.Size() ? graphStarts[graph + 1]
                                                          : static_cast<uint32>(nodes.Size());
        const uint32 count = end - first;
        PrefabBodyEncodeResult encoded(allocator);
        Array<GraphExternal> externals(allocator);
        if (auto made = EncodePrefabNodesImpl(
                allocator, objects, types, access, configuration, nodes.Slice(first, count),
                nodeInfo.Slice(first, count), nodeEntities.Slice(first, count), encoded, failure,
                omitted, &peers, &externals, profileId, allowEmptyRequired);
            !made) {
            return made;
        }

        if (auto collected = collect(encoded); !collected) {
            return collected;
        }

        push(encoded, first, count);
        PrefabArchetypeGraph& made = out[out.Size() - 1];
        if (!made.imports.TryReserve(externals.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // slot 순 외부 대상 → 원형 노드 번호다(원형 밖·회수된 weak 대상은 없음 표지).
        for (const GraphExternal& external : externals) {
            const uint32* target = index.Find(external.target);
            if (target != nullptr && *target >= first && *target < end) {
                Log::Error(LogPrefab,
                           "Prefab graph {Graph} imports its own node {Node}; the encoder must "
                           "write it as a graph node",
                           graph, *target);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (target == nullptr && !external.weakOnly) {
                Log::Error(LogPrefab,
                           "Prefab graph {Graph} has a strong import of an object outside the "
                           "archetype; the encoder must reject it",
                           graph);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            // 쿠킹이 뺀 노드(살아 있지만 게임에 없다)를 가리키는 weak는 없음 표지다 — 그래프 하나일
            // 때 hook이 null로 쓰는 것과 같다(16.38.1절 E7). 강한 참조는 hook이 이미 거부했다.
            if (target == nullptr && omitted != nullptr &&
                ContainsSortedHandle(omitted->handles, external.target)) {
                (void)made.imports.TryPushBack(PrefabGraphImportNone);
                continue;
            }

            // weak Import 정책은 hook에 묻지 않는다: 저장 때 회수된 대상(빈 TypeId)만 없음
            // 표지이고, 살아 있는 원형 밖 대상은 그래프 하나일 때 hook이 거부하는 것과 같게
            // 거부한다(16.38.1절 E4 — 조용히 null로 쓰지 않는다).
            if (target == nullptr && !(external.type == TypeId{})) {
                Log::Error(LogPrefab,
                           "Prefab archetype references an object of type {Type} outside the "
                           "archetype; world references outside a prefab are not saved",
                           external.type);
                return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabExternalReference,
                                        ErrorCode::InvalidArgument);
            }

            (void)made.imports.TryPushBack(target != nullptr ? *target : PrefabGraphImportNone);
        }
    }

    return Result<void>::Success();
}

void ClearEncodeResult(PrefabBodyEncodeResult& out) noexcept {
    out.bytes.Clear();
    out.nodeInfo.Clear();
    out.description.types.Clear();
    out.description.subobjects.Clear();
    out.description.objectCount = 0;
    out.softUses.Clear();
    out.classUses.Clear();
    out.crossReferences.Clear();
    out.nodes.Clear();
}

// 진단 없는 실패에도 failure.error를 채운다(호출자가 진단을 다시 써도 앞 실패가 남지 않는다).
Result<void> FinishWithDiagnostic(Result<void> result, AssetDiagnostic* failure) noexcept {
    if (!result && failure != nullptr && failure->error == ErrorCode::None) {
        failure->error = result.Error();
    }

    return result;
}

} // namespace

Result<void> EncodePrefabNodes(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                               const ObjectAccessContext& access,
                               ClassDefaultsConfiguration configuration,
                               Span<const ObjectHandle> nodes, Span<const PrefabNodeInfo> nodeInfo,
                               Span<const Guid> nodeEntities, PrefabBodyEncodeResult& out,
                               AssetDiagnostic* failure,
                               const PrefabOmittedNodes* omitted) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    ClearEncodeResult(out);
    auto made = EncodePrefabNodesImpl(allocator, objects, types, access, configuration, nodes,
                                      nodeInfo, nodeEntities, out, failure, omitted);
    if (!made) {
        ClearEncodeResult(out);
    }

    return FinishWithDiagnostic(Move(made), failure);
}

Result<void> EncodeRefreshedPrefabBody(Allocator& allocator, ObjectRegistry& objects,
                                       TypeRegistry& types, const ObjectAccessContext& access,
                                       Span<const ObjectHandle> nodes,
                                       Span<const PrefabNodeInfo> known,
                                       PrefabBodyEncodeResult& out,
                                       AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    ClearEncodeResult(out);
    if (known.Size() > nodes.Size()) {
        return FinishWithDiagnostic(Result<void>::Failure(ErrorCode::InvalidArgument), failure);
    }

    // 중첩 대상을 가리키던 자리는 본문에 null로 저장되어 있고 그 행은 따로 있다. 중첩 Actor를
    // 가리키는 SoftEntityId는 저장할 때 검사한 값이라 다시 보지 않는다.
    EncodedNodes encoded(allocator);
    if (auto made = EncodeNodesCore(allocator, objects, types, access,
                                    ClassDefaultsConfiguration::Editor, nodes, {}, nullptr, encoded,
                                    failure, nullptr, nullptr, {}, true, true, true);
        !made) {
        return FinishWithDiagnostic(Move(made), failure);
    }

    Array<PrefabNodeInfo> nodeInfo(allocator);
    if (!nodeInfo.TryReserve(nodes.Size()) || !nodeInfo.TryAppend(known)) {
        return FinishWithDiagnostic(Result<void>::Failure(ErrorCode::OutOfMemory), failure);
    }

    // 본문을 저장한 뒤 클래스에 새로 생긴 선언 부분이다. NodeGuid는 저장과 같은 식이다.
    for (usize index = known.Size(); index < nodes.Size(); ++index) {
        const GraphNodeTableEntry& entry = encoded.table[index];
        usize owner = 0;
        if (entry.kind != GraphNodeKindDeclaredSubobject || !OwnerIndex(entry, index, owner)) {
            Log::Error(LogPrefab,
                       "Prefab body gained an object that is not a class subobject while its "
                       "removed class subobjects were being dropped (node {Index})",
                       index);
            return FinishWithDiagnostic(Result<void>::Failure(ErrorCode::InvalidArgument), failure);
        }

        PrefabNodeInfo info;
        info.kind = PrefabNodeKind::ClassSubobject;
        info.subobject = entry.subobject;
        info.node = PrefabSubobjectNodeGuid(nodeInfo[owner].node, entry.subobject);
        (void)nodeInfo.TryPushBack(info);
    }

    MoveEncoded(encoded, Move(nodeInfo), out);
    return Result<void>::Success();
}

Result<void> EncodePrefabGraphs(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                                const ObjectAccessContext& access,
                                ClassDefaultsConfiguration configuration,
                                Span<const ObjectHandle> nodes, Span<const PrefabNodeInfo> nodeInfo,
                                Span<const Guid> nodeEntities, Span<const uint32> graphStarts,
                                Array<PrefabArchetypeGraph>& out, AssetDiagnostic* failure,
                                const PrefabOmittedNodes* omitted,
                                Array<WorldBodySoftUse>* softUses, Array<TypeId>* classUses,
                                StringView profileId, bool allowEmptyRequired) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    out.Clear();
    if (softUses != nullptr) {
        softUses->Clear();
    }

    if (classUses != nullptr) {
        classUses->Clear();
    }

    auto made = EncodePrefabGraphsImpl(allocator, objects, types, access, configuration, nodes,
                                       nodeInfo, nodeEntities, graphStarts, out, failure, omitted,
                                       softUses, classUses, profileId, allowEmptyRequired);
    if (!made) {
        out.Clear();
        if (softUses != nullptr) {
            softUses->Clear();
        }

        if (classUses != nullptr) {
            classUses->Clear();
        }
    }

    return FinishWithDiagnostic(Move(made), failure);
}

PrefabNestedTargets::PrefabNestedTargets(Allocator& allocator) noexcept
    : allocator_(allocator), objects_(allocator), addresses_(allocator), entities_(allocator) {
}

Result<void> PrefabNestedTargets::AddObject(ObjectHandle object, Span<const Guid> path,
                                            const Guid& node) noexcept {
    bool zeroStep = false;
    for (const Guid& step : path) {
        zeroStep = zeroStep || step == Guid{};
    }

    if (object.IsNull() || path.IsEmpty() || zeroStep || node == Guid{}) {
        Log::Error(LogPrefab,
                   "Prefab nested target table got an empty object, path, path element or node "
                   "for node {Node}",
                   node);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (objects_.Contains(object)) {
        Log::Error(LogPrefab, "Prefab nested target table already holds the object for node {Node}",
                   node);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PrefabNodeAddress address(allocator_);
    if (!address.instancePath.TryAppend(path) || !addresses_.TryReserve(addresses_.Size() + 1)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    address.node = node;
    if (auto inserted = objects_.Insert(object, static_cast<uint32>(addresses_.Size()));
        !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    (void)addresses_.TryPushBack(Move(address));
    return Result<void>::Success();
}

Result<void> PrefabNestedTargets::AddEntity(const Guid& entity) noexcept {
    if (entity == Guid{}) {
        Log::Error(LogPrefab, "Prefab nested target table got a zero entity");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto added = entities_.Add(entity); !added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

const PrefabNodeAddress* PrefabNestedTargets::Find(ObjectHandle object) const noexcept {
    const uint32* index = objects_.Find(object);
    return index != nullptr ? &addresses_[*index] : nullptr;
}

bool PrefabNestedTargets::HasEntity(const Guid& entity) const noexcept {
    return entities_.Contains(entity);
}

Guid PrefabSubobjectNodeGuid(const Guid& owner, const Guid& subobject) noexcept {
    return DeriveGuid(StringView(PrefabSubobjectNodeDomain), owner, subobject);
}

ObjectGraphLimits MakePrefabGraphLimits() noexcept {
    ObjectGraphLimits limits;
    limits.maxObjects = MaxPrefabNodes;
    limits.maxExternalReferences = MaxPrefabGraphImports;
    limits.maxTotalFields = MaxPrefabTotalFields;
    limits.maxTotalElements = MaxPrefabTotalElements;
    limits.maxBytes = MaxPrefabBodyBytes;
    limits.maxValueBytes = MaxPrefabValueBytes;
    limits.maxWork =
        PrefabGraphWorkPerUnit * (uint64{MaxPrefabTotalFields} + uint64{MaxPrefabTotalElements} +
                                  uint64{MaxPrefabBodyBytes});
    limits.maxMigrationBytes = MaxPrefabValueBytes;
    return limits;
}

Result<void> EncodePrefabBody(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                              const ObjectAccessContext& access, Span<const ObjectHandle> roots,
                              const PrefabNodeGuids& guids, PrefabBodyEncodeResult& out,
                              AssetDiagnostic* failure, WorldBodyRewrite rewrite,
                              const PrefabNestedTargets* nested, bool packStructArrays) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    ClearEncodeResult(out);
    auto made = EncodePrefabBodyImpl(allocator, objects, types, access, roots, guids, out, failure,
                                     rewrite, nested, packStructArrays);
    if (!made) {
        ClearEncodeResult(out);
    }

    return FinishWithDiagnostic(Move(made), failure);
}

namespace {

Result<void> ValidatePrefabNodeInfoImpl(Allocator& allocator, Span<const uint8> body,
                                        Span<const PrefabNodeInfo> nodeInfo,
                                        AssetDiagnostic* failure,
                                        PrefabNodeGuidScope scope) noexcept {
    Array<GraphNodeTableEntry> table(allocator);
    if (auto read = ReadGraphNodeTable(allocator, body, MakePrefabGraphLimits(), table); !read) {
        return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                read.Error());
    }

    auto mismatch = [&]() noexcept {
        return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                ErrorCode::CorruptData);
    };
    if (table.Size() != nodeInfo.Size()) {
        return mismatch();
    }

    for (usize index = 0; index < table.Size(); ++index) {
        const GraphNodeTableEntry& entry = table[index];
        const PrefabNodeInfo& info = nodeInfo[index];
        if (entry.kind == GraphNodeKindDeclaredSubobject) {
            usize owner = 0;
            if (!OwnerIndex(entry, index, owner) || info.kind != PrefabNodeKind::ClassSubobject ||
                !(info.subobject == entry.subobject) ||
                !(info.node == PrefabSubobjectNodeGuid(nodeInfo[owner].node, entry.subobject))) {
                return mismatch();
            }
        } else if (info.kind != PrefabNodeKind::Object || !(info.subobject == Guid{})) {
            return mismatch();
        }
    }

    if (scope == PrefabNodeGuidScope::Address) {
        for (const PrefabNodeInfo& info : nodeInfo) {
            if (info.node == Guid{}) {
                return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabDuplicateNodeGuid,
                                        ErrorCode::CorruptData);
            }
        }

        return Result<void>::Success();
    }

    Array<Guid> all(allocator);
    if (!all.TryReserve(nodeInfo.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PrefabNodeInfo& info : nodeInfo) {
        (void)all.TryPushBack(info.node);
    }

    algo::Sort(all.View(), &PrefabGuidLess);
    if (HasZeroOrDuplicate(all.View())) {
        return PrefabFail<void>(failure, AssetDiagnosticCode::PrefabDuplicateNodeGuid,
                                ErrorCode::CorruptData);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ValidatePrefabNodeInfo(Allocator& allocator, Span<const uint8> body,
                                    Span<const PrefabNodeInfo> nodeInfo, AssetDiagnostic* failure,
                                    PrefabNodeGuidScope scope) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    return FinishWithDiagnostic(
        ValidatePrefabNodeInfoImpl(allocator, body, nodeInfo, failure, scope), failure);
}

bool IsAttachParentPath(Span<const PathStep> path) noexcept {
    return !path.IsEmpty() && path[0].fieldId == AttachParentFieldId();
}

Result<bool> IsPrefabCrossReferenceSlot(ObjectRegistry& objects, const ObjectAccessContext& access,
                                        ObjectHandle owner, Span<const PathStep> path,
                                        bool weak) noexcept {
    auto shape =
        JudgeCrossReferenceShape(objects, access, owner, path, weak, AttachParentFieldId());
    if (!shape) {
        return Result<bool>::Failure(shape.Error());
    }

    return Result<bool>::Success(shape.Value() == NestedRejectReason::None);
}

namespace {

bool SameNodeInfo(Span<const PrefabNodeInfo> left, Span<const PrefabNodeInfo> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index].node == right[index].node) || left[index].kind != right[index].kind ||
            !(left[index].subobject == right[index].subobject)) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<bool> PrefabBodyPacksArrays(Span<const uint8> body) noexcept {
    auto version = ReadGraphFormatVersion(body);
    if (!version) {
        return Result<bool>::Failure(version.Error());
    }

    return Result<bool>::Success(version.Value() >= PackedObjectGraphFormatVersion);
}

Result<PrefabNormalizedRevision> ComputePrefabNormalizedRevision(
    Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
    const ObjectAccessContext& access, Span<const ObjectHandle> roots, const PrefabNodeGuids& guids,
    AssetId self, Span<const PrefabNodeInfo> expectedNodeInfo,
    const PrefabCompositionView& composition, AssetDiagnostic* failure,
    const PrefabNestedTargets* nested, WorldBodyRewrite duplicate, bool packStructArrays) noexcept {
    using Out = PrefabNormalizedRevision;
    const Span<const PackageAssetRemap> group = duplicate.table;
    PrefabBodyEncodeResult normalized(allocator);
    const PackageAssetRemap selfRewrite[] = {{self, PrefabSelfReference}};
    Span<const PackageAssetRemap> rewrite(selfRewrite);
    // 묶음 표가 있으면 self 행만 표지로 바꾼 표다(from 차례 그대로 — 16.39.2절 G8).
    Array<PackageAssetRemap> merged(allocator);
    if (!group.IsEmpty()) {
        if (auto reserved = merged.TryReserve(group.Size() + 1); !reserved) {
            return PrefabFail<Out>(failure, AssetDiagnosticCode::None, reserved.Error());
        }

        bool placed = false;
        for (const PackageAssetRemap& row : group) {
            if (!placed && !PrefabGuidLess(row.from.value, self.value)) {
                (void)merged.TryPushBack(selfRewrite[0]);
                placed = true;
                if (row.from == self) {
                    continue;
                }
            }

            (void)merged.TryPushBack(row);
        }

        if (!placed) {
            (void)merged.TryPushBack(selfRewrite[0]);
        }

        rewrite = merged.View();
    }

    if (auto made =
            EncodePrefabBody(allocator, objects, types, access, roots, guids, normalized, failure,
                             WorldBodyRewrite{rewrite, duplicate.textCopy, duplicate.textIds},
                             nested, packStructArrays);
        !made) {
        return Result<Out>::Failure(made.Error());
    }

    if (!expectedNodeInfo.IsEmpty() &&
        !SameNodeInfo(normalized.nodeInfo.View(), expectedNodeInfo)) {
        Log::Error(LogPrefab,
                   "Prefab {Prefab} body encoded with different node guids on a second pass; the "
                   "node guid callback must return the same guid for the same node",
                   self.value);
        return PrefabFail<Out>(failure, AssetDiagnosticCode::PrefabDuplicateNodeGuid,
                               ErrorCode::InvalidArgument);
    }

    // softUses는 바꾼 뒤 값이다(Core 수집 규칙 — 치환한 id로 수집한다).
    Out result;
    for (const WorldBodySoftUse& use : normalized.softUses) {
        result.selfReference = result.selfReference || use.value.asset == PrefabSelfReference;
    }

    const bool composed =
        !composition.base.IsNull() || !composition.nested.IsEmpty() ||
        !composition.crossReferences.IsEmpty() || !composition.aliases.IsEmpty() ||
        !composition.pathAliases.IsEmpty() ||
        (composition.overrides != nullptr && !IsEmptyPrefabOverrideSet(*composition.overrides));
    if (!composed) {
        result.contentRevision =
            ComputePrefabContentRevision(normalized.bytes.View(), normalized.nodeInfo.View());
        return Result<Out>::Success(result);
    }

    NamePool* names = objects.Names();
    if (names == nullptr) {
        Log::Error(LogPrefab,
                   "Prefab {Prefab} revision needs a name pool to read its nested and variant "
                   "override names",
                   self.value);
        return PrefabFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    auto revision = ComputePrefabContentRevision(*names, normalized.bytes.View(),
                                                 normalized.nodeInfo.View(), composition);
    if (!revision) {
        return PrefabFail<Out>(failure, AssetDiagnosticCode::None, revision.Error());
    }

    result.contentRevision = revision.Value();
    return Result<Out>::Success(result);
}

} // namespace rocks
