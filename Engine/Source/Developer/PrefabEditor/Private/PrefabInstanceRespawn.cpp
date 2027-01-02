#include "PrefabInstanceRespawn.h"

#include <Base/Compiler.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Object/FieldCodecHooks.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLimits.h>
#include <World/Actor.generated.h>
#include <World/LevelTransform.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>

// 추적 인스턴스 다시 spawn 공용 부품이다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.18절 —
// 15.29.20–15.29.22절 규칙 그대로).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabRespawn{"Prefab"};

// SceneComponent attachParent 필드 ID다(World 부착 구조 — 행으로 다시 잇지 않는다).
Guid AttachParentField() noexcept {
    for (const FieldSchema& field : GeneratedType<SceneComponent>::Schema().fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == "attachParent") {
            return field.id;
        }
    }

    return Guid{};
}

// 본문 훑기 hook이다: 바깥 대상 가운데 다시 spawn할 인스턴스 객체(어느 인스턴스의 주소 번호가 있는
// handle)를 가리키는 자리를 모으고 늘 Null을 돌려준다(byte는 버린다). SoftEntityId 값의 Entity도
// 모은다(R4 Warning). 번호가 없지만 Outer 사슬에 인스턴스 Actor가 있는 대상(수집이 뺀 객체)은
// Warning만 낸다(15.29.22절).
class RowWalkHooks final : public FieldCodecHooks {
public:
    RowWalkHooks(ObjectRegistry& objects, const ObjectAccessContext& access,
                 Span<PrefabRespawnPrepared* const> instances,
                 const HashSet<ObjectHandle>& instanceActors, Span<const ObjectHandle> nodes,
                 const Guid& attachParent, AssetId asset, PrefabRespawnRows& out) noexcept
        : objects_(objects), access_(access), instances_(instances),
          instanceActors_(instanceActors), nodes_(nodes), attachParent_(attachParent),
          asset_(asset), out_(out) {
    }

    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo& info) noexcept override {
        using Out = Result<ExternalAdmission>;
        if (info.objectIndex >= nodes_.Size()) {
            return Out::Success(ExternalAdmission::Null);
        }

        uint32 slot = 0;
        const uint32* number = nullptr;
        for (; slot < instances_.Size() && number == nullptr; ++slot) {
            number = instances_[slot]->numbers.Find(info.target);
        }

        if (number == nullptr) {
            if (InInstance(info.target)) {
                Log::Warning(LogPrefabRespawn,
                             "Prefab {Prefab} body node {Index} field {Field} references an "
                             "instance object outside the instance record; the reference keeps "
                             "its old handle after the instance respawns",
                             asset_.value, info.objectIndex,
                             info.path.IsEmpty() ? Guid{} : info.path[0].fieldId);
            }

            return Out::Success(ExternalAdmission::Null);
        }

        // 다시 쓸 수 없는 자리 — World 부착 구조와 Map 키·값·Set 원소 단계 — 는 모으지
        // 않는다(저장도 거부하는 자리다).
        bool rewritable = !info.path.IsEmpty() && info.path[0].fieldId != attachParent_;
        for (const PathStep& step : info.path) {
            if (step.selector != PathSelector::None && step.selector != PathSelector::Index) {
                rewritable = false;
            }
        }

        if (!rewritable) {
            Log::Warning(LogPrefabRespawn,
                         "Prefab {Prefab} body node {Index} field {Field} references an instance "
                         "object through a slot that is not relinked after the instance respawns",
                         asset_.value, info.objectIndex,
                         info.path.IsEmpty() ? Guid{} : info.path[0].fieldId);
            return Out::Success(ExternalAdmission::Null);
        }

        PrefabRespawnRow row;
        row.referrer = nodes_[info.objectIndex];
        row.pathOffset = static_cast<uint32>(out_.steps.Size());
        row.pathCount = static_cast<uint32>(info.path.Size());
        row.slot = slot - 1;
        row.target = *number;
        row.weak = info.weak;
        if (auto copied = out_.steps.TryAppend(info.path); !copied) {
            return Out::Failure(copied.Error());
        }

        if (auto pushed = out_.rows.TryPushBack(row); !pushed) {
            return Out::Failure(pushed.Error());
        }

        return Out::Success(ExternalAdmission::Null);
    }

    Result<const void*> SubstituteStruct(const FieldCodecFrame&, TypeId type, const void*,
                                         const void* in) noexcept override {
        if (type == GeneratedType<SoftEntityId>::Id()) {
            const Guid entity = static_cast<const SoftEntityId*>(in)->entity;
            if (!(entity == Guid{})) {
                if (auto pushed = out_.entities.TryPushBack(entity); !pushed) {
                    return Result<const void*>::Failure(pushed.Error());
                }
            }
        }

        return Result<const void*>::Success(in);
    }

    // 처음 받은 진단을 기억한다(훑기가 실패할 때 오류 로그에 쓴다).
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        if (!reported_) {
            reported_ = true;
            reportedKind_ = static_cast<uint32>(diagnostic.kind);
            reportedNode_ = diagnostic.objectIndex;
            reportedField_ = diagnostic.field;
            reportedValue_ = diagnostic.value;
        }

        return Result<void>::Success();
    }

    // 실패 로그다(첫 진단이 있으면 그 종류·노드·필드·값).
    void LogFailure(const Guid& instance, ErrorCode error) const noexcept {
        Log::Error(LogPrefabRespawn,
                   "Prefab {Prefab} could not walk its body references before respawning instance "
                   "{Instance}: {Error} (first diagnostic kind {Kind} node {Index} field {Field} "
                   "value {Value})",
                   asset_.value, instance, ErrorCodeName(error), reportedKind_, reportedNode_,
                   reportedField_, reportedValue_);
    }

private:
    // target이나 그 Outer 사슬의 객체가 인스턴스 Actor인지다(Outer 사슬은 Registry가 유한하게
    // 지킨다).
    bool InInstance(ObjectHandle target) const noexcept {
        for (ObjectHandle at = target; !at.IsNull();) {
            if (instanceActors_.Contains(at)) {
                return true;
            }

            auto outer = objects_.GetOuter(access_, at);
            if (!outer) {
                return false;
            }

            at = outer.Value();
        }

        return false;
    }

    ObjectRegistry& objects_;
    ObjectAccessContext access_;
    Span<PrefabRespawnPrepared* const> instances_;
    const HashSet<ObjectHandle>& instanceActors_;
    Span<const ObjectHandle> nodes_;
    Guid attachParent_;
    AssetId asset_;
    PrefabRespawnRows& out_;
    bool reported_ = false;
    uint32 reportedKind_ = 0;
    uint32 reportedNode_ = 0;
    Guid reportedField_{};
    int64 reportedValue_ = 0;
};

// 훑을 본문 노드를 모은다(15.29.22절 M1): level의 살아 있는 Actor 가운데 추적 인스턴스 Actor도
// excluded(함께 파괴될 Actor)도 아닌 것과 그 Inner(DepthFirst). 연 뒤 놓은 Actor도 든다.
Result<void> CollectBodyNodes(World& world, PrefabWorld& prefabs, ObjectHandle level,
                              Span<const ObjectHandle> excluded,
                              Array<ObjectHandle>& out) noexcept {
    Allocator& allocator = prefabs.GetAllocator();
    Array<ObjectHandle> actors(allocator);
    bool listed = true;
    world.ForEachActor(
        [&](ObjectHandle actor) noexcept { listed = listed && actors.TryPushBack(actor); });

    if (!listed) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    for (const ObjectHandle actor : actors) {
        if (actor.IsNull() || world.IsPendingDestroy(actor) ||
            prefabs.InstanceOf(actor).IsValid()) {
            continue;
        }

        auto owner = world.GetActorLevel(actor);
        if (!owner || owner.Value() != level) {
            continue;
        }

        bool skip = false;
        for (const ObjectHandle other : excluded) {
            skip = skip || other == actor;
        }

        if (skip) {
            continue;
        }

        auto lease = objects.AcquireType(access, actor);
        if (!lease) {
            if (lease.Error() == ErrorCode::StaleHandle || lease.Error() == ErrorCode::Destroyed) {
                continue;
            }

            return Result<void>::Failure(lease.Error());
        }

        if (auto pushed = out.TryPushBack(actor); !pushed) {
            return pushed;
        }

        if (auto collected = objects.CollectInners(access, actor, InnerOrder::DepthFirst, out);
            !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Guid EntityOf(World& world, ObjectHandle actor) noexcept {
    auto entity =
        world.With<Actor>(actor, [](Actor& owner) noexcept { return owner.GetEntityGuid(); });
    return entity ? entity.Value() : Guid{};
}

// 모은 진단을 호출자 칸에 붙이거나(null이면) Warning 로그로 남긴다.
void FlushIssues(const PrefabRespawnInput& input, Span<const PrefabOverrideIssue> issues) noexcept {
    if (issues.IsEmpty()) {
        return;
    }

    if (input.issues != nullptr && input.issues->TryAppend(issues)) {
        return;
    }

    LogPrefabOverrideIssues(input.asset, issues);
}

// 지정한 원형·기록으로 추적 spawn한다(SpawnPrefabPlacement와 같은 칸 — variant는 열기처럼
// clearUnmatchedEntities). 배치 기록은 레벨 좌표라 옮긴 Level이면 레벨 Transform을 곱해 World
// 좌표에 펼친다(Docs/Design/Prefab 16.42절 T4, 16.45.13절).
Result<PrefabInstanceId> SpawnState(const PrefabRespawnPrepared& prepared,
                                    const SharedPtr<const PrefabArchetype>& archetype,
                                    const PrefabPlacement& placement, ObjectHandle level,
                                    Array<PrefabOverrideIssue>* issues,
                                    AssetDiagnostic* failure) noexcept {
    PrefabWorld& prefabs = *prepared.prefabs;
    auto levelTransform = prefabs.GetWorld().GetLevelTransform(level);
    if (!levelTransform) {
        return Result<PrefabInstanceId>::Failure(levelTransform.Error());
    }

    SpawnPrefabParams params;
    params.level = level;
    params.transform = IsIdentityLevelTransform(levelTransform.Value())
                           ? placement.transform
                           : ApplyLevelTransformTo(levelTransform.Value(), placement.transform,
                                                   LevelTransformParts::All());
    params.instanceGuid = placement.instanceGuid;
    params.entityFrame = placement.entityFrame.View();
#if ROCKS_WITH_EDITOR_DATA
    params.label = placement.label.View();
    params.folderId = placement.folderId;
#endif
    params.tracked = true;
    params.fromLevel = prepared.fromLevel;
    params.overrides =
        IsEmptyPrefabOverrideSet(placement.overrides) ? nullptr : &placement.overrides;
    params.issues = issues;
    params.clearUnmatchedEntities = prepared.variant;
    auto spawned = SpawnPrefabArchetype(prefabs, archetype, params, {}, nullptr, failure);
    if (!spawned) {
        return Result<PrefabInstanceId>::Failure(spawned.Error());
    }

    if (!spawned.Value().instance.IsValid()) {
        return Result<PrefabInstanceId>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<PrefabInstanceId>::Success(spawned.Value().instance);
}

// slot 행을 live 인스턴스의 같은 주소 노드로 다시 쓴다(15.29.20절 7).
void RelinkRows(World& world, PrefabWorld& prefabs, PrefabInstanceId live,
                const PrefabRespawnRows& rows, uint32 slot, const PrefabOverrideSet& addresses,
                AssetId asset, Array<PrefabOverrideIssue>& issues) noexcept {
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    for (const PrefabRespawnRow& row : rows.rows) {
        if (row.slot != slot) {
            continue;
        }

        const Span<const PathStep> path = rows.PathOf(row);
        const PrefabNodeAddress& address = addresses.addresses[row.target - 1];
        auto found = FindPrefabNode(prefabs, live, address);
        ObjectHandle target;
        bool removed = false;
        if (found) {
            target = found.Value();
        } else if (found.Error() == ErrorCode::NotFound ||
                   found.Error() == ErrorCode::StaleHandle ||
                   found.Error() == ErrorCode::Destroyed) {
            removed = true;
        } else {
            Log::Error(LogPrefabRespawn,
                       "Prefab {Prefab} body reference to instance node {Node} could not find its "
                       "target after the respawn: {Error}",
                       asset.value, address.node, ErrorCodeName(found.Error()));
            PushPrefabEditIssue(issues, AssetDiagnosticCode::PrefabOverridePathInvalid,
                                PrefabOverrideEntryKind::CrossReference, PrefabOverrideBodyEntry,
                                address.node, PrefabIssueNoPath);
            continue;
        }

        Result<void> written = Result<void>::Success();
        if (row.weak) {
            written =
                PathRestoreWeakReference(objects, access, row.referrer, PropertyPath{path}, target);
        } else {
            FieldValue value(prefabs.GetAllocator());
            value.kind = ValueKind::ObjectReference;
            value.reference = target;
            written = PathWrite(objects, access, row.referrer, PropertyPath{path}, value);
        }

        if (!written) {
            Log::Error(LogPrefabRespawn,
                       "Prefab {Prefab} body reference to instance node {Node} could not be "
                       "rewritten after the respawn: {Error}",
                       asset.value, address.node, ErrorCodeName(written.Error()));
            PushPrefabEditIssue(issues, AssetDiagnosticCode::PrefabOverridePathInvalid,
                                PrefabOverrideEntryKind::CrossReference, PrefabOverrideBodyEntry,
                                address.node, PrefabIssueNoPath);
            continue;
        }

        if (removed) {
            PushPrefabEditIssue(issues, AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                                PrefabOverrideEntryKind::CrossReference, PrefabOverrideBodyEntry,
                                address.node, PrefabIssueNoPath);
        }
    }
}

// 부술 객체가 새 인스턴스의 어느 객체로 이어지는지 적는다. 부수기 전에 모으고(Collect) 자리를 모두
// 잡아 두어 부순 뒤에는 할당하지 않는다.
class ReplacedObjects {
public:
    ReplacedObjects(Allocator& allocator, const PrefabRespawnInput& input) noexcept
        : allocator_(allocator), numbered_(allocator), hidden_(allocator), used_(allocator),
          pairs_(input.replaced), ended_(input.ended) {
    }

    // roots(부술 Actor)와 그 안의 객체를 모은다. 오류: 할당 실패, CollectInners의 오류.
    Result<void> Collect(World& world, Span<const ObjectHandle> roots,
                         const HashMap<ObjectHandle, uint32>& numbers) noexcept {
        HashSet<ObjectHandle> seen(allocator_);
        Array<ObjectHandle> objects(allocator_);
        Array<ObjectHandle> loose(allocator_);
        for (const ObjectHandle root : roots) {
            if (root.IsNull() || world.IsPendingDestroy(root) || seen.Contains(root)) {
                continue;
            }

#if ROCKS_WITH_EDITOR_DATA
            const uint32* number = numbers.Find(root);
            if (number != nullptr && world.IsActorTemporarilyHiddenInEditor(root)) {
                if (auto pushed = hidden_.TryPushBack(*number); !pushed) {
                    return pushed;
                }
            }
#endif

            if (auto added = seen.Add(root); !added) {
                return Result<void>::Failure(added.Error());
            }

            if (pairs_ == nullptr) {
                continue;
            }

            objects.Clear();
            if (auto pushed = objects.TryPushBack(root); !pushed) {
                return pushed;
            }

            if (auto inners = world.Objects().CollectInners(world.Access(), root,
                                                            InnerOrder::DepthFirst, objects);
                !inners) {
                return inners;
            }

            for (const ObjectHandle object : objects) {
                const uint32* found = numbers.Find(object);
                auto pushed = found != nullptr ? numbered_.TryPushBack(Numbered{object, *found})
                                               : loose.TryPushBack(object);
                if (!pushed) {
                    return pushed;
                }
            }
        }

        if (pairs_ == nullptr) {
            return Result<void>::Success();
        }

        if (!used_.Reserve(numbered_.Size()) || !pairs_->TryReserve(numbered_.Size()) ||
            !ended_->TryReserve(numbered_.Size() + loose.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return ended_->TryAppend(loose.View());
    }

    // 살아난 인스턴스에서 짝을 찾고 숨긴 Actor를 다시 숨긴다. addresses는 번호를 매긴 기록이다.
    void Link(World& world, PrefabWorld& prefabs, PrefabInstanceId live,
              const PrefabOverrideSet& addresses) noexcept {
#if ROCKS_WITH_EDITOR_DATA
        for (const uint32 number : hidden_) {
            auto found = FindPrefabNode(prefabs, live, addresses.addresses[number - 1]);
            if (found) {
                (void)world.With<Actor>(found.Value(), [](Actor& actor) noexcept {
                    actor.SetTemporarilyHiddenInEditor(true);
                });
            }
        }
#endif

        for (const Numbered& entry : numbered_) {
            auto found = FindPrefabNode(prefabs, live, addresses.addresses[entry.number - 1]);
            // 사라진 root의 주소와 그 자리를 이은 root의 주소는 같은 객체를 찾는다. 짝은 하나만
            // 둔다.
            if (found && !used_.Contains(found.Value()) && used_.Add(found.Value())) {
                (void)pairs_->TryPushBack(ObjectReplacement{entry.object, found.Value()});
            } else {
                (void)ended_->TryPushBack(entry.object);
            }
        }
    }

    // 인스턴스를 잃었다. 모두 짝이 없다.
    void Lose() noexcept {
        for (const Numbered& entry : numbered_) {
            (void)ended_->TryPushBack(entry.object);
        }
    }

private:
    struct Numbered {
        ObjectHandle object;
        uint32 number = 0;
    };

    Allocator& allocator_;
    Array<Numbered> numbered_;
    Array<uint32> hidden_;
    HashSet<ObjectHandle> used_;
    Array<ObjectReplacement>* pairs_ = nullptr;
    Array<ObjectHandle>* ended_ = nullptr;
};

} // namespace

Result<PrefabInstanceId> PrefabEditFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset,
                                        AssetDiagnosticCode code) noexcept {
    if (failure != nullptr && failure->error == ErrorCode::None) {
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        if (failure->asset.IsNull()) {
            failure->asset = asset;
        }
    }

    return Result<PrefabInstanceId>::Failure(error);
}

void PushPrefabEditIssue(Array<PrefabOverrideIssue>& issues, AssetDiagnosticCode code,
                         PrefabOverrideEntryKind kind, uint32 entry, const Guid& node,
                         uint32 path) noexcept {
    PrefabOverrideIssue issue;
    issue.code = code;
    issue.kind = kind;
    issue.entry = entry;
    issue.node = node;
    issue.path = path;
    if (!issues.TryPushBack(issue)) {
        // 진단 칸을 늘리지 못하면 로그로 남긴다(편집 결과는 그대로다).
        Log::Warning(LogPrefabRespawn,
                     "Prefab instance respawn could not record a diagnostic for node {Node}", node);
    }
}

Result<void> CopyPrefabEditPlacement(const PrefabPlacement& source, PrefabPlacement& out) noexcept {
    out.instanceGuid = source.instanceGuid;
    out.baseRevision = source.baseRevision;
    out.transform = source.transform;
#if ROCKS_WITH_EDITOR_DATA
    out.folderId = source.folderId;
    if (auto named = out.label.TryAssign(source.label.View()); !named) {
        return named;
    }
#endif

    out.layerRevisions.Clear();
    out.entityFrame.Clear();
    if (!out.layerRevisions.TryAppend(source.layerRevisions.View()) ||
        !out.entityFrame.TryAppend(source.entityFrame.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto assigned = out.prefab.TryAssign(source.prefab.asset, StringView()); !assigned) {
        return assigned;
    }

    return CopyPrefabOverrideSet(source.overrides, out.overrides);
}

bool PrefabRespawnRows::HoldsEntity(const Guid& entity) const noexcept {
    for (const Guid& held : entities) {
        if (held == entity) {
            return true;
        }
    }

    return false;
}

Result<void> PreparePrefabRespawn(PrefabLevelPlacements& placements, PrefabInstanceId instance,
                                  const PrefabPlacementCaptureInput& capture, bool variant,
                                  AssetId asset, PrefabRespawnPrepared& out,
                                  AssetDiagnostic* failure) noexcept {
    auto fail = [&](ErrorCode error) noexcept {
        (void)PrefabEditFail(failure, error, asset);
        return Result<void>::Failure(error);
    };

    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    if (world.Kind() != WorldKind::Editor ||
        prefabs.Configuration() != ClassDefaultsConfiguration::Editor) {
        Log::Error(LogPrefabRespawn,
                   "Prefab {Prefab} instance respawn runs only in an editor world with the editor "
                   "configuration",
                   asset.value);
        return fail(ErrorCode::Unsupported);
    }

    if (auto settled = world.Settle(); !settled) {
        return fail(settled.Error());
    }

    const PrefabInstanceRecord* record = prefabs.FindInstance(instance);
    if (record == nullptr || record->archetype.Get() == nullptr) {
        return fail(ErrorCode::StaleHandle);
    }

    out.placements = &placements;
    out.prefabs = &prefabs;
    out.world = &world;
    out.record = record;
    out.id = instance;
    out.variant = variant;
    // 추적 항목은 살아 있는 Actor가 하나라도 있을 때만 있고, 한 인스턴스의 Actor는 함께 편입한다.
    for (const ObjectHandle actor : record->actors) {
        out.fromLevel = out.fromLevel || world.IsActorFromLevel(actor);
    }

    PrefabPlacementCaptureInput captured = capture;
    captured.numbers = &out.numbers;
    captured.frameMismatches = &out.frameMismatches;
    if (auto made = CapturePrefabPlacement(prefabs, instance, captured, out.current.placement,
                                           &out.captureIssues, failure);
        !made) {
        return fail(made.Error());
    }

    out.current.archetype = record->archetype;
    return Result<void>::Success();
}

Result<void> WalkPrefabRespawnRows(World& world, PrefabWorld& prefabs, ObjectHandle level,
                                   Span<PrefabRespawnPrepared* const> instances,
                                   Span<const ObjectHandle> excluded, AssetId asset,
                                   PrefabRespawnRows& out, AssetDiagnostic* failure) noexcept {
    auto fail = [&](ErrorCode error) noexcept {
        (void)PrefabEditFail(failure, error, asset);
        return Result<void>::Failure(error);
    };

    // 여러 인스턴스 훑기의 전제다(부르는 쪽 계약 — 전파는 나누는 대상을 미리 뺀다): 모두 level
    // 안이고, 주소 번호가 있는 handle을 두 인스턴스가 나누지 않는다(같은 Actor를 두 fill이 준 경우
    // — 처음 slot이 이기면 두 S가 그 Actor를 각자 추가 노드로 기록한다).
    HashSet<ObjectHandle> numbered(prefabs.GetAllocator());
    for (usize index = 0; index < instances.Size(); ++index) {
        const PrefabRespawnPrepared& prepared = *instances[index];
        if (prepared.record == nullptr || prepared.record->level != level) {
            Log::Error(LogPrefabRespawn,
                       "Prefab {Prefab} respawn walk got an instance outside the walked level",
                       asset.value);
            return fail(ErrorCode::InvalidArgument);
        }

        bool shared = false;
        ErrorCode error = ErrorCode::None;
        prepared.numbers.ForEach([&](const ObjectHandle& handle, const uint32&) noexcept {
            if (numbered.Contains(handle)) {
                shared = true;
            } else if (auto added = numbered.Add(handle); !added) {
                error = added.Error();
            }
        });
        if (error != ErrorCode::None) {
            return fail(error);
        }

        if (shared) {
            Log::Error(LogPrefabRespawn,
                       "Prefab {Prefab} instance {Instance} shares an object with another instance "
                       "respawned in the same walk; the same actor was given to two instances",
                       asset.value, prepared.record->instanceGuid);
            return fail(ErrorCode::InvalidArgument);
        }
    }

    Allocator& allocator = prefabs.GetAllocator();
    Array<ObjectHandle> body(allocator);
    if (auto collected = CollectBodyNodes(world, prefabs, level, excluded, body); !collected) {
        return fail(collected.Error());
    }

    // 다시 spawn할 인스턴스 Actor와 함께 파괴될 Actor다(수집이 뺀 객체 Warning 판정).
    HashSet<ObjectHandle> instanceActors(allocator);
    for (const PrefabRespawnPrepared* prepared : instances) {
        for (const ObjectHandle actor : prepared->record->actors) {
            if (auto added = instanceActors.Add(actor); !added) {
                return fail(added.Error());
            }
        }
    }

    for (const ObjectHandle actor : excluded) {
        if (auto added = instanceActors.Add(actor); !added) {
            return fail(added.Error());
        }
    }

    if (body.IsEmpty()) {
        return Result<void>::Success();
    }

    RowWalkHooks hooks(world.Objects(), world.Access(), instances, instanceActors, body.View(),
                       AttachParentField(), asset, out);
    ObjectGraphSaveOptions options;
    options.externals = GraphExternalPolicy::Admit;
    options.unsaveable = UnsaveablePolicy::Keep;
    options.limits = MakePrefabGraphLimits();
    options.hooks = &hooks;
    // 선언 subobject 노드는 NodeTable 없이 표현할 수 없다(그래프 저장이 InvalidArgument). 본문
    // Actor는 모두 같은 Level을 Outer로 두고 Inner는 DepthFirst로 Outer 뒤에 온다.
    options.writeNodeTable = true;
    auto walked =
        SaveObjectGraphSet(allocator, world.Objects(), world.Access(), body.View(), options);
    if (!walked) {
        hooks.LogFailure(instances.IsEmpty() ? Guid{} : instances[0]->record->instanceGuid,
                         walked.Error());
        return fail(walked.Error());
    }

    return Result<void>::Success();
}

Result<PrefabInstanceId>
RespawnPrefabInstance(PrefabRespawnPrepared& prepared, const PrefabRespawnRows& rows, uint32 slot,
                      const PrefabRespawnInput& input, const SharedPtr<const PrefabArchetype>& next,
                      const PrefabPlacement& placement, Span<const PrefabOverrideIssue> nextIssues,
                      AssetDiagnostic* failure) noexcept {
    using Out = Result<PrefabInstanceId>;
    const AssetId asset = input.asset;
    World& world = *prepared.world;
    PrefabWorld& prefabs = *prepared.prefabs;
    Allocator& allocator = prefabs.GetAllocator();
    // 같은 Level의 앞 인스턴스 다시 spawn이 장부를 옮겼을 수 있다(16.20절).
    prepared.record = prefabs.FindInstance(prepared.id);
    if (prepared.record == nullptr) {
        return PrefabEditFail(failure, ErrorCode::StaleHandle, asset);
    }

    const PrefabInstanceRecord& record = *prepared.record;
    const PrefabInstanceId old = prepared.id;
    const ObjectHandle level = record.level;
    const Guid instanceGuid = record.instanceGuid;

    // 4. before 사본(상태 불변 — 실패하면 그대로 돌려준다).
    if (input.before != nullptr) {
        if (auto copied =
                CopyPrefabEditPlacement(prepared.current.placement, input.before->placement);
            !copied) {
            return PrefabEditFail(failure, copied.Error(), asset);
        }

        input.before->archetype = prepared.current.archetype;
    }

    // R4 — 세션이 더한 Actor를 가리키는 본문 SoftEntityId(다시 쓰지 않는다 — spawn 뒤 Warning).
    struct EntityWarning {
        Guid old;
        Guid node;
    };

    Array<EntityWarning> entityWarnings(allocator);
    for (const ObjectHandle root : input.addedRoots) {
        if (root.IsNull() || world.IsPendingDestroy(root) || input.guids.nodeGuid == nullptr) {
            continue;
        }

        const Guid entity = EntityOf(world, root);
        if (entity == Guid{} || !rows.HoldsEntity(entity)) {
            continue;
        }

        auto node = input.guids.nodeGuid(root, input.guids.user);
        if (node && !entityWarnings.TryPushBack(EntityWarning{entity, node.Value()})) {
            return PrefabEditFail(failure, ErrorCode::OutOfMemory, asset);
        }
    }

    // 옛 인스턴스 handle(세션 대응표에서 잊을 것)과 파괴할 Actor를 미리 모은다.
    Array<ObjectHandle> forget(allocator);
    Array<ObjectHandle> destroy(allocator);
    bool collectedHandles =
        destroy.TryAppend(record.actors.View()) && destroy.TryAppend(input.addedRoots);
    if (collectedHandles && input.forget != nullptr) {
        collectedHandles = forget.TryReserve(prepared.numbers.Count()).IsOk();
        if (collectedHandles) {
            prepared.numbers.ForEach([&](const ObjectHandle& handle, const uint32&) noexcept {
                (void)forget.TryPushBack(handle);
            });
        }
    }

    if (!collectedHandles) {
        return PrefabEditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    ReplacedObjects objects(allocator, input);
    if (auto collected = objects.Collect(world, destroy.View(), prepared.numbers); !collected) {
        if (input.ended != nullptr) {
            input.ended->Clear();
        }

        return PrefabEditFail(failure, collected.Error(), asset);
    }

    // 5. 파괴 → Settle. 여기부터 상태 불변이 아니다.
    prepared.record = nullptr;
    ErrorCode destroyError = ErrorCode::None;
    for (const ObjectHandle actor : destroy) {
        if (actor.IsNull() || world.IsPendingDestroy(actor)) {
            continue;
        }

        if (auto destroyed = world.DestroyActor(actor); !destroyed) {
            if (destroyed.Error() == ErrorCode::StaleHandle ||
                destroyed.Error() == ErrorCode::Destroyed) {
                continue;
            }

            if (destroyError == ErrorCode::None) {
                destroyError = destroyed.Error();
            }
        }
    }

    auto update = [&](PrefabInstanceId live) noexcept {
        if (input.replace != nullptr) {
            input.replace(old, live, input.user);
        }

        if (input.forget != nullptr) {
            for (const ObjectHandle handle : forget) {
                input.forget(handle, input.user);
            }
        }

        if (input.current != nullptr) {
            *input.current = live;
        }
    };

    auto lose = [&](ErrorCode error) noexcept {
        Log::Error(LogPrefabRespawn,
                   "Prefab {Prefab} instance {Instance} was lost while respawning: {Error}",
                   asset.value, instanceGuid, ErrorCodeName(error));
        objects.Lose();
        update(PrefabInstanceId{});
        return PrefabEditFail(failure, error, asset);
    };

    if (auto settled = world.Settle(); !settled) {
        return lose(settled.Error());
    }

    if (destroyError != ErrorCode::None) {
        Log::Error(LogPrefabRespawn,
                   "Prefab {Prefab} instance {Instance} could not destroy all of its actors; "
                   "some of them may remain in the world",
                   asset.value, instanceGuid);
        return lose(destroyError);
    }

    // 6. spawn(다음 원형) — 실패하면 바꾸기 전 상태로 되돌린다. 진단은 고른 결과의 것만 남긴다.
    Array<PrefabOverrideIssue> issues(allocator);
    ErrorCode spawnError = ErrorCode::None;
    PrefabInstanceId live;
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    Array<PrefabOverrideIssue> spawnIssues(allocator);
    auto spawned = SpawnState(prepared, next, placement, level, &spawnIssues, failure);
    if (spawned) {
        live = spawned.Value();
        (void)issues.TryAppend(nextIssues);
        (void)issues.TryAppend(spawnIssues.View());
    } else {
        spawnError = spawned.Error();
        spawnIssues.Clear();
        AssetDiagnostic restoreFailure;
        auto restored = SpawnState(prepared, prepared.current.archetype, prepared.current.placement,
                                   level, &spawnIssues, &restoreFailure);
        if (!restored) {
            Log::Error(LogPrefabRespawn,
                       "Prefab {Prefab} instance {Instance} could not be restored after a "
                       "failed respawn: {Error}",
                       asset.value, instanceGuid, ErrorCodeName(restored.Error()));
            return lose(spawnError);
        }

        live = restored.Value();
        (void)issues.TryAppend(prepared.captureIssues.View());
        (void)issues.TryAppend(spawnIssues.View());
    }

    // 7. 행 다시 잇기(성공이든 되돌림이든 살아 있는 인스턴스에).
    RelinkRows(world, prefabs, live, rows, slot, prepared.current.placement.overrides, asset,
               issues);
    objects.Link(world, prefabs, live, prepared.current.placement.overrides);

    // R4 Warning(새 Entity는 살아 있는 인스턴스에서 읽는다).
    for (const EntityWarning& warning : entityWarnings) {
        auto found = FindPrefabNode(prefabs, live, warning.node);
        const Guid entity = found ? EntityOf(world, found.Value()) : Guid{};
        Log::Warning(LogPrefabRespawn,
                     "Prefab {Prefab} body has a soft entity reference to session actor {Old}, "
                     "which is instance node {New} after the respawn; the reference is not "
                     "rewritten",
                     asset.value, warning.old, entity);
    }

    // 8. 갱신.
    prepared.id = live;
    update(live);
    FlushIssues(input, issues.View());
    if (spawnError != ErrorCode::None) {
        return PrefabEditFail(failure, spawnError, asset);
    }

    return Out::Success(live);
}

} // namespace rocks
