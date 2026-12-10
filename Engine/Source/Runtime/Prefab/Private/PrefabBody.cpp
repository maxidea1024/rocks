#include "PrefabBodyNodes.h"
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabRevision.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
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

// 인코딩 hook이다: 집합 밖 참조는 모두 거부하고(대상 타입을 남긴다) SoftEntityId 값의 entity를
// 모은다(저장은 값을 바꾸지 않는다).
class PrefabEncodeHooks final : public FieldCodecHooks {
public:
    explicit PrefabEncodeHooks(Allocator& allocator) noexcept : entities_(allocator) {
    }

    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo& info) noexcept override {
        if (!rejected_) {
            rejected_ = true;
            rejectedType_ = info.targetType;
        }

        return Result<ExternalAdmission>::Success(ExternalAdmission::Reject);
    }

    Result<const void*> SubstituteStruct(const FieldCodecFrame&, TypeId type, const void*,
                                         const void* in) noexcept override {
        if (type == GeneratedType<SoftEntityId>::Id()) {
            const Guid entity = static_cast<const SoftEntityId*>(in)->entity;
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

    Array<Guid>& Entities() noexcept {
        return entities_;
    }

private:
    Array<Guid> entities_;
    bool rejected_ = false;
    TypeId rejectedType_{};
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
// Runtime 출처 — 14.4절) Actor인지 돌려준다.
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

    auto unsaveable = IsUnsaveableObject(objects, access, node, lease.Value());
    if (!unsaveable) {
        return Result<bool>::Failure(unsaveable.Error());
    }

    if (unsaveable.Value() || level.Value()) {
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
        : encoded(allocator), table(allocator), actors(allocator), entities(allocator) {
    }

    WorldBodyEncodeResult encoded;
    Array<GraphNodeTableEntry> table;
    // 노드마다 Actor인지와 그 entityGuid(Actor가 아니면 0)다.
    Array<bool> actors;
    Array<Guid> entities;
};

// nodes(Outer가 앞)를 그 순서 그대로 인코딩한다: 노드 수 한도, 저장 가능 검사, 집합 밖 참조 거부
// (PrefabExternalReference), 집합 안 Actor entity가 아닌 SoftEntityId 거부, NodeTable 읽기.
// EncodePrefabBody와 EncodePrefabNodes가 함께 쓴다(Docs/Design/Prefab 15.16절).
Result<void> EncodeNodesCore(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                             const ObjectAccessContext& access,
                             ClassDefaultsConfiguration configuration,
                             Span<const ObjectHandle> nodes, WorldBodySoftRewrite rewrite,
                             EncodedNodes& out, AssetDiagnostic* failure) noexcept {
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

    PrefabEncodeHooks hooks(allocator);
    WorldBodyEncodeOptions options;
    options.configuration = configuration;
    options.limits = MakePrefabGraphLimits();
    options.nodes = WorldBodyNodePolicy::Fixed;
    // 집합 밖 저장 불가 대상도 Admit에서 거부되게 한다(기본 Exclude는 묻기 전에 null로 쓴다).
    options.unsaveable = UnsaveablePolicy::Keep;
    options.rewrite = rewrite;
    options.hooks = &hooks;
    if (auto made = EncodeWorldBody(allocator, objects, types, access, nodes, options, out.encoded);
        !made) {
        if (hooks.Rejected()) {
            Log::Error(LogPrefab,
                       "Prefab archetype references an object of type {Type} outside the "
                       "archetype; world references outside a prefab are not saved",
                       hooks.RejectedType());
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

    // SoftEntityId 값은 집합 안 Actor의 entity만 가리킨다.
    for (const Guid& entity : hooks.Entities()) {
        if (!ContainsSorted(own.View(), entity)) {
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

    return Result<void>::Success();
}

void MoveEncoded(EncodedNodes& encoded, Array<PrefabNodeInfo>&& nodeInfo,
                 PrefabBodyEncodeResult& out) noexcept {
    out.bytes = Move(encoded.encoded.bytes);
    out.nodeInfo = Move(nodeInfo);
    out.description = Move(encoded.encoded.description);
    out.softUses = Move(encoded.encoded.softUses);
}

// EncodePrefabBody 본체다(out은 비어 있다 — 성공하면 채운다).
Result<void> EncodePrefabBodyImpl(Allocator& allocator, ObjectRegistry& objects,
                                  TypeRegistry& types, const ObjectAccessContext& access,
                                  Span<const ObjectHandle> roots, const PrefabNodeGuids& guids,
                                  PrefabBodyEncodeResult& out, AssetDiagnostic* failure,
                                  WorldBodySoftRewrite rewrite) noexcept {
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
    if (auto made =
            EncodeNodesCore(allocator, objects, types, access, ClassDefaultsConfiguration::Editor,
                            nodes.View(), rewrite, encoded, failure);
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
    return Result<void>::Success();
}

// EncodePrefabNodes 본체다(out은 비어 있다 — 성공하면 채운다).
Result<void> EncodePrefabNodesImpl(Allocator& allocator, ObjectRegistry& objects,
                                   TypeRegistry& types, const ObjectAccessContext& access,
                                   ClassDefaultsConfiguration configuration,
                                   Span<const ObjectHandle> nodes,
                                   Span<const PrefabNodeInfo> nodeInfo,
                                   Span<const Guid> nodeEntities, PrefabBodyEncodeResult& out,
                                   AssetDiagnostic* failure) noexcept {
    if (nodeInfo.Size() != nodes.Size() || nodeEntities.Size() != nodes.Size()) {
        Log::Error(LogPrefab,
                   "Prefab body encode was given {Info} node info entries and {Entities} node "
                   "entities for {Nodes} nodes",
                   nodeInfo.Size(), nodeEntities.Size(), nodes.Size());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EncodedNodes encoded(allocator);
    if (auto made = EncodeNodesCore(allocator, objects, types, access, configuration, nodes, {},
                                    encoded, failure);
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

    MoveEncoded(encoded, Move(copied), out);
    return Result<void>::Success();
}

void ClearEncodeResult(PrefabBodyEncodeResult& out) noexcept {
    out.bytes.Clear();
    out.nodeInfo.Clear();
    out.description.types.Clear();
    out.description.subobjects.Clear();
    out.description.objectCount = 0;
    out.softUses.Clear();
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
                               AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    ClearEncodeResult(out);
    auto made = EncodePrefabNodesImpl(allocator, objects, types, access, configuration, nodes,
                                      nodeInfo, nodeEntities, out, failure);
    if (!made) {
        ClearEncodeResult(out);
    }

    return FinishWithDiagnostic(Move(made), failure);
}

Guid PrefabSubobjectNodeGuid(const Guid& owner, const Guid& subobject) noexcept {
    return DeriveGuid(StringView(PrefabSubobjectNodeDomain), owner, subobject);
}

ObjectGraphLimits MakePrefabGraphLimits() noexcept {
    ObjectGraphLimits limits;
    limits.maxObjects = MaxPrefabNodes;
    limits.maxExternalReferences = 0;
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
                              AssetDiagnostic* failure, WorldBodySoftRewrite rewrite) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    ClearEncodeResult(out);
    auto made = EncodePrefabBodyImpl(allocator, objects, types, access, roots, guids, out, failure,
                                     rewrite);
    if (!made) {
        ClearEncodeResult(out);
    }

    return FinishWithDiagnostic(Move(made), failure);
}

namespace {

Result<void> ValidatePrefabNodeInfoImpl(Allocator& allocator, Span<const uint8> body,
                                        Span<const PrefabNodeInfo> nodeInfo,
                                        AssetDiagnostic* failure) noexcept {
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
                                    Span<const PrefabNodeInfo> nodeInfo,
                                    AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    return FinishWithDiagnostic(ValidatePrefabNodeInfoImpl(allocator, body, nodeInfo, failure),
                                failure);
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

Result<PrefabNormalizedRevision> ComputePrefabNormalizedRevision(
    Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
    const ObjectAccessContext& access, Span<const ObjectHandle> roots, const PrefabNodeGuids& guids,
    AssetId self, Span<const PrefabNodeInfo> expectedNodeInfo,
    const PrefabCompositionView& composition, AssetDiagnostic* failure) noexcept {
    using Out = PrefabNormalizedRevision;
    PrefabBodyEncodeResult normalized(allocator);
    if (auto made = EncodePrefabBody(allocator, objects, types, access, roots, guids, normalized,
                                     failure, WorldBodySoftRewrite{self, PrefabSelfReference});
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
        !composition.crossReferences.IsEmpty() ||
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
