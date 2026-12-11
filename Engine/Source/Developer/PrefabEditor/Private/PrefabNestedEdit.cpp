#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabResolve.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>
#include <PrefabEditor/PrefabNestedEdit.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>

// 편집 세션 인스턴스의 추가 중첩 더하기·빼기다(Docs/Design/Prefab/14-Pf6e3AddedNested.ko.md
// 15.29.18·15.29.20절 PF6e3b).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabNestedEdit{"Prefab"};

// 진단 없는 실패도 failure의 error·asset을 채운다(앞 단계가 채운 진단은 그대로 둔다).
Result<PrefabInstanceId> EditFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset,
                                  AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
    if (failure != nullptr && failure->error == ErrorCode::None) {
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        if (failure->asset.IsNull()) {
            failure->asset = asset;
        }
    }

    return Result<PrefabInstanceId>::Failure(error);
}

void PushIssue(Array<PrefabOverrideIssue>& issues, AssetDiagnosticCode code,
               PrefabOverrideEntryKind kind, uint32 entry, const Guid& node,
               uint32 path = 0) noexcept {
    PrefabOverrideIssue issue;
    issue.code = code;
    issue.kind = kind;
    issue.entry = entry;
    issue.node = node;
    issue.path = path;
    if (!issues.TryPushBack(issue)) {
        // 진단 칸을 늘리지 못하면 로그로 남긴다(편집 결과는 그대로다).
        Log::Warning(LogPrefabNestedEdit,
                     "Prefab nested edit could not record a diagnostic for node {Node}", node);
    }
}

// 모은 진단을 호출자 칸에 붙이거나(null이면) Warning 로그로 남긴다.
void FlushIssues(const PrefabInstanceEditInput& input, AssetId asset,
                 Span<const PrefabOverrideIssue> issues) noexcept {
    if (issues.IsEmpty()) {
        return;
    }

    if (input.issues != nullptr && input.issues->TryAppend(issues)) {
        return;
    }

    LogPrefabOverrideIssues(asset, issues);
}

Result<void> CopyPlacement(const PrefabPlacement& source, PrefabPlacement& out) noexcept {
    out.instanceGuid = source.instanceGuid;
    out.baseRevision = source.baseRevision;
    out.transform = source.transform;
    if (auto assigned = out.prefab.TryAssign(source.prefab.asset, StringView()); !assigned) {
        return assigned;
    }

    return CopyPrefabOverrideSet(source.overrides, out.overrides);
}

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

// 세션 본문이 인스턴스 객체를 가리키는 자리 하나다(15.29.20절 3).
struct RelinkRow {
    ObjectHandle referrer;
    // 경로 단계는 hook의 평평한 저장소에 있다.
    uint32 pathOffset = 0;
    uint32 pathCount = 0;
    // 바꾸기 전 기록의 주소 번호다(1부터 — addresses[번호 - 1]).
    uint32 target = 0;
    bool weak = false;
};

// 본문 훑기 hook이다: 바깥 대상 가운데 인스턴스 객체(주소 번호가 있는 handle)를 가리키는 자리를
// 모으고 늘 Null을 돌려준다(byte는 버린다). SoftEntityId 값의 Entity도 모은다(R4 Warning).
// 번호가 없지만 Outer 사슬에 인스턴스 Actor가 있는 대상(수집이 뺀 객체)은 Warning만
// 낸다(15.29.22절).
class RowWalkHooks final : public FieldCodecHooks {
public:
    RowWalkHooks(Allocator& allocator, ObjectRegistry& objects, const ObjectAccessContext& access,
                 const HashMap<ObjectHandle, uint32>& numbers,
                 const HashSet<ObjectHandle>& instanceActors, Span<const ObjectHandle> nodes,
                 const Guid& attachParent, AssetId asset) noexcept
        : rows_(allocator), steps_(allocator), entities_(allocator), objects_(objects),
          access_(access), numbers_(numbers), instanceActors_(instanceActors), nodes_(nodes),
          attachParent_(attachParent), asset_(asset) {
    }

    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo& info) noexcept override {
        using Out = Result<ExternalAdmission>;
        if (info.objectIndex >= nodes_.Size()) {
            return Out::Success(ExternalAdmission::Null);
        }

        const uint32* number = numbers_.Find(info.target);
        if (number == nullptr) {
            if (InInstance(info.target)) {
                Log::Warning(LogPrefabNestedEdit,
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
            Log::Warning(LogPrefabNestedEdit,
                         "Prefab {Prefab} body node {Index} field {Field} references an instance "
                         "object through a slot that is not relinked after the instance respawns",
                         asset_.value, info.objectIndex,
                         info.path.IsEmpty() ? Guid{} : info.path[0].fieldId);
            return Out::Success(ExternalAdmission::Null);
        }

        RelinkRow row;
        row.referrer = nodes_[info.objectIndex];
        row.pathOffset = static_cast<uint32>(steps_.Size());
        row.pathCount = static_cast<uint32>(info.path.Size());
        row.target = *number;
        row.weak = info.weak;
        if (auto copied = steps_.TryAppend(info.path); !copied) {
            return Out::Failure(copied.Error());
        }

        if (auto pushed = rows_.TryPushBack(row); !pushed) {
            return Out::Failure(pushed.Error());
        }

        return Out::Success(ExternalAdmission::Null);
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
    void LogFailure(AssetId asset, const Guid& instance, ErrorCode error) const noexcept {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} could not walk its body references before respawning instance "
                   "{Instance}: {Error} (first diagnostic kind {Kind} node {Index} field {Field} "
                   "value {Value})",
                   asset.value, instance, ErrorCodeName(error), reportedKind_, reportedNode_,
                   reportedField_, reportedValue_);
    }

    Span<const RelinkRow> Rows() const noexcept {
        return rows_.View();
    }

    Span<const PathStep> PathOf(const RelinkRow& row) const noexcept {
        return Span<const PathStep>(steps_.Data() + row.pathOffset, row.pathCount);
    }

    bool HoldsEntity(const Guid& entity) const noexcept {
        for (const Guid& held : entities_) {
            if (held == entity) {
                return true;
            }
        }

        return false;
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

    Array<RelinkRow> rows_;
    Array<PathStep> steps_;
    Array<Guid> entities_;
    ObjectRegistry& objects_;
    ObjectAccessContext access_;
    const HashMap<ObjectHandle, uint32>& numbers_;
    const HashSet<ObjectHandle>& instanceActors_;
    Span<const ObjectHandle> nodes_;
    Guid attachParent_;
    AssetId asset_;
    bool reported_ = false;
    uint32 reportedKind_ = 0;
    uint32 reportedNode_ = 0;
    Guid reportedField_{};
    int64 reportedValue_ = 0;
};

// 훑을 본문 노드를 모은다(15.29.22절 M1): level의 살아 있는 Actor 가운데 추적 인스턴스 Actor도
// excluded(함께 파괴될 세션 Actor)도 아닌 것과 그 Inner(DepthFirst). 연 뒤 놓은 Actor도 든다.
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

// handle과 그 Inner(살아 있으면)를 out 끝에 더한다.
Result<void> AppendWithInners(World& world, ObjectHandle handle,
                              Array<ObjectHandle>& out) noexcept {
    if (handle.IsNull()) {
        return Result<void>::Success();
    }

    if (auto pushed = out.TryPushBack(handle); !pushed) {
        return pushed;
    }

    if (auto collected =
            world.Objects().CollectInners(world.Access(), handle, InnerOrder::DepthFirst, out);
        !collected) {
        if (collected.Error() == ErrorCode::StaleHandle ||
            collected.Error() == ErrorCode::Destroyed) {
            return Result<void>::Success();
        }

        return collected;
    }

    return Result<void>::Success();
}

// Actor의 대표 SceneComponent의 부착 부모다(없거나 읽지 못하면 null).
ObjectHandle AttachParentOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& owner) noexcept { return owner.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return ObjectHandle{};
    }

    auto parent = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& component) noexcept { return component.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

Guid EntityOf(World& world, ObjectHandle actor) noexcept {
    auto entity =
        world.With<Actor>(actor, [](Actor& owner) noexcept { return owner.GetEntityGuid(); });
    return entity ? entity.Value() : Guid{};
}

// path가 G 층 경로(머리가 G)인지다.
bool UnderLayer(Span<const Guid> path, const Guid& layer) noexcept {
    return !path.IsEmpty() && path[0] == layer;
}

} // namespace

// 세션 인스턴스 다시 spawn의 공통 길이다(15.29.20절 공통 절차).
struct PrefabNestedEditAccess {
    // 입력 검사·Settle·지금 상태 Capture까지(모두 상태 불변)의 결과다.
    struct Prepared {
        explicit Prepared(Allocator& allocator) noexcept
            : current(allocator), numbers(allocator), captureIssues(allocator) {
        }

        PrefabLevelPlacements* placements = nullptr;
        PrefabWorld* prefabs = nullptr;
        World* world = nullptr;
        const PrefabInstanceRecord* record = nullptr;
        PrefabInstanceId id;
        bool variant = false;
        // 바꾸기 전 상태 S(지금 Capture와 지금 원형)다.
        PrefabInstanceEditState current;
        // S의 주소 번호 대응이다(인스턴스 객체 handle → S 주소 번호).
        HashMap<ObjectHandle, uint32> numbers;
        // S Capture 진단이다(호출자 칸에는 끝에서만 붙인다 — 15.29.22절 R1).
        Array<PrefabOverrideIssue> captureIssues;
    };

    static bool Contains(const PrefabEditSession& session, PrefabInstanceId id,
                         bool& variant) noexcept {
        if (id.IsValid() && session.variant_ == id) {
            variant = true;
            return true;
        }

        for (const PrefabInstanceId nested : session.nested_) {
            if (id.IsValid() && nested == id) {
                variant = false;
                return true;
            }
        }

        return false;
    }

    // 세션의 old 자리를 next로 바꾼다(next 무효 = 잃음).
    static void Replace(PrefabEditSession& session, PrefabInstanceId old,
                        PrefabInstanceId next) noexcept {
        if (session.variant_ == old) {
            session.variant_ = next;
            return;
        }

        for (PrefabInstanceId& nested : session.nested_) {
            if (nested == old) {
                nested = next;
                return;
            }
        }
    }

    // 1. 입력 검사 → Settle → 추적 항목 → 지금 상태 Capture(상태 불변).
    static Result<void> Prepare(PrefabEditSession& session, const PrefabInstanceEditInput& input,
                                Prepared& out, AssetDiagnostic* failure) noexcept {
        const AssetId asset = session.Asset();
        auto fail = [&](ErrorCode error,
                        AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
            (void)EditFail(failure, error, asset, code);
            return Result<void>::Failure(error);
        };

        if (input.placements == nullptr || !Contains(session, input.instance, out.variant) ||
            input.capture.guids.nodeGuid == nullptr) {
            Log::Error(LogPrefabNestedEdit,
                       "Prefab {Prefab} nested edit needs placements, a session instance and the "
                       "session node guids",
                       asset.value);
            return fail(ErrorCode::InvalidArgument);
        }

        PrefabLevelPlacements& placements = *input.placements;
        PrefabWorld& prefabs = placements.Prefabs();
        World& world = prefabs.GetWorld();
        if (world.Kind() != WorldKind::Editor ||
            prefabs.Configuration() != ClassDefaultsConfiguration::Editor) {
            Log::Error(LogPrefabNestedEdit,
                       "Prefab {Prefab} nested edit runs only in an editor world with the editor "
                       "configuration",
                       asset.value);
            return fail(ErrorCode::Unsupported);
        }

        if (auto settled = world.Settle(); !settled) {
            return fail(settled.Error());
        }

        const PrefabInstanceRecord* record = prefabs.FindInstance(input.instance);
        if (record == nullptr || record->archetype.Get() == nullptr) {
            return fail(ErrorCode::StaleHandle);
        }

        out.placements = &placements;
        out.prefabs = &prefabs;
        out.world = &world;
        out.record = record;
        out.id = input.instance;

        PrefabPlacementCaptureInput capture = input.capture;
        capture.numbers = &out.numbers;
        if (auto captured =
                CapturePrefabPlacement(prefabs, input.instance, capture, out.current.placement,
                                       &out.captureIssues, failure);
            !captured) {
            return fail(captured.Error());
        }

        out.current.archetype = record->archetype;
        return Result<void>::Success();
    }

    // 2–8. 행 훑기 → before → 파괴·Settle → spawn(실패면 되돌림) → 행 다시 잇기 → 세션 갱신.
    // nextIssues는 다음 원형 spawn이 성공했을 때만 붙인다(더하기 Capture 진단, 빼기 수집·S1
    // 진단). 되돌리면 S Capture 진단을 붙인다(15.29.22절 R1).
    static Result<PrefabInstanceId>
    Respawn(PrefabEditSession& session, const PrefabInstanceEditInput& input, Prepared& prepared,
            const SharedPtr<const PrefabArchetype>& next, const PrefabPlacement& placement,
            Span<const PrefabOverrideIssue> nextIssues, AssetDiagnostic* failure) noexcept;
};

namespace {

using Prepared = PrefabNestedEditAccess::Prepared;

// 지정한 원형·기록으로 추적 spawn한다(SpawnPrefabPlacement와 같은 칸 — variant는 열기처럼
// clearUnmatchedEntities).
Result<PrefabInstanceId> SpawnState(PrefabWorld& prefabs,
                                    const SharedPtr<const PrefabArchetype>& archetype,
                                    const PrefabPlacement& placement, ObjectHandle level,
                                    bool variant, Array<PrefabOverrideIssue>* issues,
                                    AssetDiagnostic* failure) noexcept {
    SpawnPrefabParams params;
    params.level = level;
    params.transform = placement.transform;
    params.instanceGuid = placement.instanceGuid;
    params.tracked = true;
    params.overrides =
        IsEmptyPrefabOverrideSet(placement.overrides) ? nullptr : &placement.overrides;
    params.issues = issues;
    params.clearUnmatchedEntities = variant;
    auto spawned = SpawnPrefabArchetype(prefabs, archetype, params, {}, nullptr, failure);
    if (!spawned) {
        return Result<PrefabInstanceId>::Failure(spawned.Error());
    }

    if (!spawned.Value().instance.IsValid()) {
        return Result<PrefabInstanceId>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<PrefabInstanceId>::Success(spawned.Value().instance);
}

// 모은 행을 live 인스턴스의 같은 주소 노드로 다시 쓴다(15.29.20절 7).
void RelinkRows(World& world, PrefabWorld& prefabs, PrefabInstanceId live,
                const RowWalkHooks& hooks, const PrefabOverrideSet& addresses, AssetId asset,
                Array<PrefabOverrideIssue>& issues) noexcept {
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    const Span<const RelinkRow> rows = hooks.Rows();
    for (usize index = 0; index < rows.Size(); ++index) {
        const RelinkRow& row = rows[index];
        const Span<const PathStep> path = hooks.PathOf(row);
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
            Log::Error(LogPrefabNestedEdit,
                       "Prefab {Prefab} body reference to instance node {Node} could not find its "
                       "target after the respawn: {Error}",
                       asset.value, address.node, ErrorCodeName(found.Error()));
            PushIssue(issues, AssetDiagnosticCode::PrefabOverridePathInvalid,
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
            Log::Error(LogPrefabNestedEdit,
                       "Prefab {Prefab} body reference to instance node {Node} could not be "
                       "rewritten after the respawn: {Error}",
                       asset.value, address.node, ErrorCodeName(written.Error()));
            PushIssue(issues, AssetDiagnosticCode::PrefabOverridePathInvalid,
                      PrefabOverrideEntryKind::CrossReference, PrefabOverrideBodyEntry,
                      address.node, PrefabIssueNoPath);
            continue;
        }

        if (removed) {
            PushIssue(issues, AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                      PrefabOverrideEntryKind::CrossReference, PrefabOverrideBodyEntry,
                      address.node, PrefabIssueNoPath);
        }
    }
}

} // namespace

Result<PrefabInstanceId> PrefabNestedEditAccess::Respawn(
    PrefabEditSession& session, const PrefabInstanceEditInput& input, Prepared& prepared,
    const SharedPtr<const PrefabArchetype>& next, const PrefabPlacement& placement,
    Span<const PrefabOverrideIssue> nextIssues, AssetDiagnostic* failure) noexcept {
    using Out = Result<PrefabInstanceId>;
    const AssetId asset = session.Asset();
    World& world = *prepared.world;
    PrefabWorld& prefabs = *prepared.prefabs;
    Allocator& allocator = prefabs.GetAllocator();
    const PrefabInstanceRecord& record = *prepared.record;
    const PrefabInstanceId old = prepared.id;
    const ObjectHandle level = record.level;
    const Guid instanceGuid = record.instanceGuid;

    // 3. 행 모으기 — 세션 본문(Level에서 모음)을 그래프 저장으로 훑는다(byte는 버림).
    Array<ObjectHandle> body(allocator);
    if (auto collected = CollectBodyNodes(world, prefabs, level, input.capture.addedRoots, body);
        !collected) {
        return EditFail(failure, collected.Error(), asset);
    }

    HashSet<ObjectHandle> instanceActors(allocator);
    for (const ObjectHandle actor : record.actors) {
        if (auto added = instanceActors.Add(actor); !added) {
            return EditFail(failure, added.Error(), asset);
        }
    }

    for (const ObjectHandle actor : input.capture.addedRoots) {
        if (auto added = instanceActors.Add(actor); !added) {
            return EditFail(failure, added.Error(), asset);
        }
    }

    RowWalkHooks hooks(allocator, world.Objects(), world.Access(), prepared.numbers, instanceActors,
                       body.View(), AttachParentField(), asset);
    if (!body.IsEmpty()) {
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
            hooks.LogFailure(asset, instanceGuid, walked.Error());
            return EditFail(failure, walked.Error(), asset);
        }
    }

    // 4. before 사본(상태 불변 — 실패하면 그대로 돌려준다).
    if (input.before != nullptr) {
        if (auto copied = CopyPlacement(prepared.current.placement, input.before->placement);
            !copied) {
            return EditFail(failure, copied.Error(), asset);
        }

        input.before->archetype = prepared.current.archetype;
    }

    // R4 — 세션이 더한 Actor를 가리키는 본문 SoftEntityId(다시 쓰지 않는다 — spawn 뒤 Warning).
    struct EntityWarning {
        Guid old;
        Guid node;
    };

    Array<EntityWarning> entityWarnings(allocator);
    for (const ObjectHandle root : input.capture.addedRoots) {
        if (root.IsNull() || world.IsPendingDestroy(root)) {
            continue;
        }

        const Guid entity = EntityOf(world, root);
        if (entity == Guid{} || !hooks.HoldsEntity(entity)) {
            continue;
        }

        auto node = input.capture.guids.nodeGuid(root, input.capture.guids.user);
        if (node && !entityWarnings.TryPushBack(EntityWarning{entity, node.Value()})) {
            return EditFail(failure, ErrorCode::OutOfMemory, asset);
        }
    }

    // 옛 인스턴스 handle(세션 대응표에서 Forget할 것)과 파괴할 Actor를 미리 모은다.
    Array<ObjectHandle> forget(allocator);
    Array<ObjectHandle> destroy(allocator);
    bool collectedHandles = forget.TryReserve(prepared.numbers.Count()) &&
                            destroy.TryAppend(record.actors.View()) &&
                            destroy.TryAppend(input.capture.addedRoots);
    if (collectedHandles) {
        prepared.numbers.ForEach([&](const ObjectHandle& handle, const uint32&) noexcept {
            (void)forget.TryPushBack(handle);
        });
    }

    if (!collectedHandles) {
        return EditFail(failure, ErrorCode::OutOfMemory, asset);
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

    auto forgetOld = [&]() noexcept {
        for (const ObjectHandle handle : forget) {
            session.Forget(handle);
        }
    };

    auto lose = [&](ErrorCode error) noexcept {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} edit instance {Instance} was lost while respawning: {Error}",
                   asset.value, instanceGuid, ErrorCodeName(error));
        Replace(session, old, PrefabInstanceId{});
        forgetOld();
        if (input.current != nullptr) {
            *input.current = PrefabInstanceId{};
        }

        return EditFail(failure, error, asset);
    };

    if (auto settled = world.Settle(); !settled) {
        return lose(settled.Error());
    }

    if (destroyError != ErrorCode::None) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} edit instance {Instance} could not destroy all of its actors; "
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
    auto spawned =
        SpawnState(prefabs, next, placement, level, prepared.variant, &spawnIssues, failure);
    if (spawned) {
        live = spawned.Value();
        (void)issues.TryAppend(nextIssues);
        (void)issues.TryAppend(spawnIssues.View());
    } else {
        spawnError = spawned.Error();
        spawnIssues.Clear();
        AssetDiagnostic restoreFailure;
        auto restored = SpawnState(prefabs, prepared.current.archetype, prepared.current.placement,
                                   level, prepared.variant, &spawnIssues, &restoreFailure);
        if (!restored) {
            Log::Error(LogPrefabNestedEdit,
                       "Prefab {Prefab} edit instance {Instance} could not be restored after a "
                       "failed respawn: {Error}",
                       asset.value, instanceGuid, ErrorCodeName(restored.Error()));
            return lose(spawnError);
        }

        live = restored.Value();
        (void)issues.TryAppend(prepared.captureIssues.View());
        (void)issues.TryAppend(spawnIssues.View());
    }

    // 7. 행 다시 잇기(성공이든 되돌림이든 살아 있는 인스턴스에).
    RelinkRows(world, prefabs, live, hooks, prepared.current.placement.overrides, asset, issues);

    // R4 Warning(새 Entity는 살아 있는 인스턴스에서 읽는다).
    for (const EntityWarning& warning : entityWarnings) {
        auto found = FindPrefabNode(prefabs, live, warning.node);
        const Guid entity = found ? EntityOf(world, found.Value()) : Guid{};
        Log::Warning(LogPrefabNestedEdit,
                     "Prefab {Prefab} body has a soft entity reference to session actor {Old}, "
                     "which is instance node {New} after the respawn; the reference is not "
                     "rewritten",
                     asset.value, warning.old, entity);
    }

    // 8. 세션 갱신.
    Replace(session, old, live);
    forgetOld();
    if (input.current != nullptr) {
        *input.current = live;
    }

    FlushIssues(input, asset, issues.View());
    if (spawnError != ErrorCode::None) {
        return EditFail(failure, spawnError, asset);
    }

    return Out::Success(live);
}

namespace {

// 공개 함수 첫머리: failure를 비우고 current에 지금 id를 둔다(상태 불변 실패면 그대로 남는다).
void Start(const PrefabInstanceEditInput& input, AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    if (input.current != nullptr) {
        *input.current = input.instance;
    }
}

// 지금 원형의 층 재료다(기준 원형과 층마다 원형 — 평범한 원형이면 그 원형과 빈 목록).
const SharedPtr<const PrefabArchetype>& LayerBase(const Prepared& prepared) noexcept {
    const SharedPtr<const PrefabArchetype>& archetype = prepared.current.archetype;
    return archetype->LayeredBase().Get() != nullptr ? archetype->LayeredBase() : archetype;
}

// 층 원형을 만든다(names는 World Registry pool — 편집기 공급과 같다).
Result<SharedPtr<const PrefabArchetype>>
MakeLayered(Prepared& prepared, const SharedPtr<const PrefabArchetype>& base,
            const PrefabOverrideSet& set, Span<const SharedPtr<const PrefabArchetype>> layers,
            AssetDiagnostic* failure) noexcept {
    ObjectRegistry& registry = prepared.world->Objects();
    return MakePrefabLayeredArchetype(prepared.prefabs->GetAllocator(), registry.Types(),
                                      registry.Names(), base, set, layers, failure);
}

// G가 지금 인스턴스 안의 NodeGuid·경로 머리·추가 노드와 겹치는지다.
bool OverlapsInstance(const Prepared& prepared, const Guid& node) noexcept {
    const PrefabArchetype& archetype = *prepared.current.archetype;
    for (const PrefabNodeInfo& info : archetype.NodeInfo()) {
        if (info.node == node) {
            return true;
        }
    }

    for (const PrefabArchetypePath& path : archetype.Paths()) {
        if (UnderLayer(path.path.View(), node)) {
            return true;
        }
    }

    const PrefabOverrideSet& set = prepared.current.placement.overrides;
    for (const PrefabNodeAddress& address : set.addresses) {
        if (address.node == node || UnderLayer(address.instancePath.View(), node)) {
            return true;
        }
    }

    return false;
}

// G 순환 판정(15.29.20절 S2 — 머리 걷기, 뿌리 = 세션 asset에 중첩 배치 G 하나).
Result<void> CheckCycle(const PrefabInstanceEditInput& input, Prepared& prepared, AssetId session,
                        const Guid& node, AssetId prefab, const Transform& transform,
                        AssetDiagnostic* failure) noexcept {
    Allocator& allocator = prepared.prefabs->GetAllocator();
    TypeRegistry& types = prepared.world->Objects().Types();
    Array<PrefabPlacement> nested(allocator);
    PrefabPlacement placement(allocator);
    placement.instanceGuid = node;
    placement.transform = transform;
    if (auto assigned = placement.prefab.TryAssign(prefab, StringView()); !assigned) {
        return assigned;
    }

    if (auto pushed = nested.TryPushBack(Move(placement)); !pushed) {
        return pushed;
    }

    PrefabArchetypeCache scratch(allocator);
    PrefabEditorArchetypes source{input.set, &scratch, &types, &allocator};
    PrefabChainRoot root;
    root.asset = session;
    root.nested = nested.View();
    auto walked = CheckPrefabResolveChain(MakeEditorPrefabResolveSources(source), allocator, types,
                                          ClassDefaultsConfiguration::Editor, root, failure);
    if (!walked) {
        // 뿌리를 지나는 순환은 호출자 입력 오류다(저장과 같은 판정 — 15.29.3절 7).
        if (walked.Error() == ErrorCode::CorruptData && failure != nullptr &&
            failure->code == AssetDiagnosticCode::PrefabCycle && failure->related == session) {
            failure->error = ErrorCode::InvalidArgument;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return walked;
    }

    return Result<void>::Success();
}

} // namespace

Result<PrefabInstanceId> RespawnPrefabEditInstance(PrefabEditSession& session,
                                                   const PrefabInstanceEditInput& input,
                                                   const PrefabInstanceEditState& state,
                                                   AssetDiagnostic* failure) noexcept {
    const AssetId asset = session.Asset();
    Start(input, failure);
    Allocator& allocator = input.placements != nullptr
                               ? input.placements->Prefabs().GetAllocator()
                               : state.placement.overrides.addresses.GetAllocator();
    Prepared prepared(allocator);
    if (auto begun = PrefabNestedEditAccess::Prepare(session, input, prepared, failure); !begun) {
        return Result<PrefabInstanceId>::Failure(begun.Error());
    }

    // state는 이 인스턴스의 기록이어야 한다(같은 열쇠·같은 기준 에셋).
    const PrefabInstanceRecord& record = *prepared.record;
    if (state.archetype.Get() == nullptr || state.archetype->Asset() != record.asset ||
        state.placement.prefab.asset != record.asset ||
        state.placement.instanceGuid != record.instanceGuid) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} respawn state does not belong to instance {Instance}",
                   asset.value, record.instanceGuid);
        return EditFail(failure, ErrorCode::InvalidArgument, asset);
    }

    // spawn의 계약(Editor 구성, 층 목록과 집합 NestedInstance 일치)을 파괴 전에 본다(15.29.22절
    // R3).
    StringView reason;
    if (state.archetype->Configuration() != ClassDefaultsConfiguration::Editor ||
        !MatchPrefabLayeredNested(state.archetype->LayeredNested(), state.placement.overrides,
                                  &reason)) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} respawn state for instance {Instance} does not match its "
                   "archetype: {Reason}",
                   asset.value, record.instanceGuid,
                   reason.IsEmpty() ? StringView("not an editor archetype") : reason);
        return EditFail(failure, ErrorCode::InvalidArgument, asset);
    }

    return PrefabNestedEditAccess::Respawn(session, input, prepared, state.archetype,
                                           state.placement, {}, failure);
}

Result<PrefabInstanceId> AddPrefabAddedNested(PrefabEditSession& session,
                                              const PrefabInstanceEditInput& input, Guid node,
                                              AssetId prefab, const Transform& transform,
                                              AssetDiagnostic* failure) noexcept {
    using Out = Result<PrefabInstanceId>;
    const AssetId asset = session.Asset();
    Start(input, failure);
    if (prefab.IsNull() || input.set == nullptr) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} add nested instance needs a prefab and a package set",
                   asset.value);
        return EditFail(failure, ErrorCode::InvalidArgument, asset);
    }

    if (prefab == asset) {
        Log::Error(LogPrefabNestedEdit, "Prefab {Prefab} cannot add an instance of itself",
                   asset.value);
        return EditFail(failure, ErrorCode::InvalidArgument, asset,
                        AssetDiagnosticCode::PrefabCycle);
    }

    if (input.placements == nullptr) {
        return EditFail(failure, ErrorCode::InvalidArgument, asset);
    }

    Allocator& allocator = input.placements->Prefabs().GetAllocator();
    Prepared prepared(allocator);
    if (auto begun = PrefabNestedEditAccess::Prepare(session, input, prepared, failure); !begun) {
        return Out::Failure(begun.Error());
    }

    // G: 0이면 발급, 아니면 인스턴스 안에서 겹치지 않아야 한다.
    if (node == Guid{}) {
        auto issued = TryNewGuid();
        if (!issued) {
            return EditFail(failure, issued.Error(), asset);
        }

        node = issued.Value();
    } else if (OverlapsInstance(prepared, node)) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} added nested instance {Node} overlaps a node or nested "
                   "instance of the edited instance",
                   asset.value, node);
        return EditFail(failure, ErrorCode::AlreadyExists, asset,
                        AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    }

    if (auto checked = CheckCycle(input, prepared, asset, node, prefab, transform, failure);
        !checked) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} cannot add nested prefab {Nested}: {Error}", asset.value,
                   prefab.value, ErrorCodeName(checked.Error()));
        return EditFail(failure, checked.Error(), asset);
    }

    // 새 G 원형 공급(MakePlacementLayeredArchetype와 같은 계약).
    const PrefabPlacementArchetypes& archetypes = input.placements->Archetypes();
    auto source = archetypes.resolve(prefab, failure, archetypes.user);
    if (!source) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} could not get the archetype of added nested prefab "
                   "{Nested}: {Error}",
                   asset.value, prefab.value, ErrorCodeName(source.Error()));
        return EditFail(failure, source.Error(), prefab);
    }

    if (source.Value().archetype.Get() == nullptr || source.Value().archetype->Asset() != prefab) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} was supplied no archetype or another asset's archetype for "
                   "added nested prefab {Nested}",
                   asset.value, prefab.value);
        return EditFail(failure, ErrorCode::InvalidArgument, prefab);
    }

    if (source.Value().lease.IsValid()) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} added nested prefab {Nested} comes from a resident (leased) "
                   "archetype supply, which a layered archetype cannot hold",
                   asset.value, prefab.value);
        return EditFail(failure, ErrorCode::Unsupported, prefab);
    }

    // P' = S + 끝에 NestedInstance(G).
    PrefabPlacement next(allocator);
    if (auto copied = CopyPlacement(prepared.current.placement, next); !copied) {
        return EditFail(failure, copied.Error(), asset);
    }

    PrefabNodeAddress address(allocator);
    address.node = node;
    PrefabAddedNode added(allocator);
    added.kind = PrefabAddedNodeKind::NestedInstance;
    added.transform = transform;
    if (auto assigned = added.prefab.TryAssign(prefab, StringView()); !assigned) {
        return EditFail(failure, assigned.Error(), asset);
    }

    if (!next.overrides.addresses.TryPushBack(Move(address)) ||
        !next.overrides.added.TryPushBack(Move(added))) {
        return EditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    // A' = 지금 층 재료 + 새 G 원형.
    Array<SharedPtr<const PrefabArchetype>> layers(allocator);
    for (const PrefabLayeredNested& layer : prepared.current.archetype->LayeredNested()) {
        if (!layers.TryPushBack(layer.archetype)) {
            return EditFail(failure, ErrorCode::OutOfMemory, asset);
        }
    }

    if (!layers.TryPushBack(source.Value().archetype)) {
        return EditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    auto made = MakeLayered(prepared, LayerBase(prepared), next.overrides, layers.View(), failure);
    if (!made) {
        return EditFail(failure, made.Error(), asset);
    }

    // P' = S + G라 S Capture 진단이 새 상태의 진단이다.
    return PrefabNestedEditAccess::Respawn(session, input, prepared, made.Value(), next,
                                           prepared.captureIssues.View(), failure);
}

Result<PrefabInstanceId> RemovePrefabAddedNested(PrefabEditSession& session,
                                                 const PrefabInstanceEditInput& input, Guid node,
                                                 AssetDiagnostic* failure) noexcept {
    using Out = Result<PrefabInstanceId>;
    const AssetId asset = session.Asset();
    Start(input, failure);
    if (input.placements == nullptr) {
        return EditFail(failure, ErrorCode::InvalidArgument, asset);
    }

    Allocator& allocator = input.placements->Prefabs().GetAllocator();
    Prepared prepared(allocator);
    if (auto begun = PrefabNestedEditAccess::Prepare(session, input, prepared, failure); !begun) {
        return Out::Failure(begun.Error());
    }

    World& world = *prepared.world;
    const PrefabInstanceRecord& record = *prepared.record;
    const PrefabArchetype& archetype = *prepared.current.archetype;
    const Span<const PrefabLayeredNested> layered = archetype.LayeredNested();
    usize removedLayer = layered.Size();
    for (usize index = 0; index < layered.Size(); ++index) {
        if (layered[index].node == node) {
            removedLayer = index;
        }
    }

    if (removedLayer == layered.Size()) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} edited instance has no added nested instance {Node}",
                   asset.value, node);
        return EditFail(failure, ErrorCode::NotFound, asset);
    }

    // 남은 층의 최소 집합 R(NestedInstance만 — 층 원형 뼈대와 수집 spawned)과 층 재료.
    PrefabOverrideSet remaining(allocator);
    Array<SharedPtr<const PrefabArchetype>> layers(allocator);
    for (usize index = 0; index < layered.Size(); ++index) {
        if (index == removedLayer) {
            continue;
        }

        const PrefabLayeredNested& layer = layered[index];
        PrefabNodeAddress address(allocator);
        address.node = layer.node;
        PrefabAddedNode added(allocator);
        added.kind = PrefabAddedNodeKind::NestedInstance;
        added.transform = layer.transform;
        if (auto assigned = added.prefab.TryAssign(layer.prefab, StringView()); !assigned) {
            return EditFail(failure, assigned.Error(), asset);
        }

        if (!remaining.addresses.TryPushBack(Move(address)) ||
            !remaining.added.TryPushBack(Move(added)) || !layers.TryPushBack(layer.archetype)) {
            return EditFail(failure, ErrorCode::OutOfMemory, asset);
        }
    }

    SharedPtr<const PrefabArchetype> next = archetype.LayeredBase();
    if (!layers.IsEmpty()) {
        auto made =
            MakeLayered(prepared, archetype.LayeredBase(), remaining, layers.View(), failure);
        if (!made) {
            return EditFail(failure, made.Error(), asset);
        }

        next = Move(made.Value());
    }

    // 노드 대응: A' 노드 k마다 지금 원형의 같은 주소 노드 handle.
    Array<ObjectHandle> nodes(allocator);
    if (!nodes.TryResize(next->NodeCount())) {
        return EditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    const Span<const PrefabNodeInfo> nextInfo = next->NodeInfo();
    for (uint32 index = 0; index < next->NodeCount(); ++index) {
        const Span<const Guid> path = next->Paths()[next->NodePaths()[index]].path.View();
        auto found = archetype.FindNode(path, nextInfo[index].node);
        if (!found || found.Value() >= record.nodes.Size()) {
            Log::Error(LogPrefabNestedEdit,
                       "Prefab {Prefab} remove nested {Layer}: node {Node} of the next archetype "
                       "is missing from the current archetype",
                       asset.value, node, nextInfo[index].node);
            return EditFail(failure, ErrorCode::InvalidArgument, asset);
        }

        nodes[index] = record.nodes[found.Value()];
    }

    // 추적 항목의 추가 노드 대응은 spawn 집합의 added와 평행하다(계약 — 다르면 파괴 전 거부).
    const PrefabOverrideSet& spawnedSet = record.overrides;
    if (record.added.Size() != spawnedSet.added.Size()) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} edited instance has {Count} added node handles for {Entries} "
                   "added entries",
                   asset.value, record.added.Size(), spawnedSet.added.Size());
        return EditFail(failure, ErrorCode::InvalidArgument, asset);
    }

    // G 층 노드와 그 아래 객체는 수집에서 뺀다(파괴하지 않는다 — removed).
    Array<ObjectHandle> removed(allocator);
    HashSet<ObjectHandle> layerHandles(allocator);
    for (uint32 index = 0; index < archetype.NodeCount(); ++index) {
        const Span<const Guid> path = archetype.Paths()[archetype.NodePaths()[index]].path.View();
        if (!UnderLayer(path, node) || index >= record.nodes.Size() ||
            record.nodes[index].IsNull()) {
            continue;
        }

        if (auto marked = layerHandles.Add(record.nodes[index]); !marked) {
            return EditFail(failure, marked.Error(), asset);
        }

        if (auto appended = AppendWithInners(world, record.nodes[index], removed); !appended) {
            return EditFail(failure, appended.Error(), asset);
        }
    }

    // S1 — 세션이 G 층 원형 노드에 바로 더한 객체(원형 노드도 추적 추가 노드도 아닌 Inner)도 함께
    // 빠진다(뺀 하위 나무의 뿌리마다 진단 — 15.29.22절 R2).
    Array<PrefabOverrideIssue> dropIssues(allocator);
    HashSet<ObjectHandle> known(allocator);
    for (const ObjectHandle handle : record.nodes) {
        if (auto marked = known.Add(handle); !marked) {
            return EditFail(failure, marked.Error(), asset);
        }
    }

    for (const PrefabSpawnedNode& spawnedNode : record.added) {
        if (auto marked = known.Add(spawnedNode.handle); !marked) {
            return EditFail(failure, marked.Error(), asset);
        }
    }

    for (const ObjectHandle handle : removed) {
        if (known.Contains(handle)) {
            continue;
        }

        auto outer = world.Objects().GetOuter(world.Access(), handle);
        if (!outer || !layerHandles.Contains(outer.Value())) {
            continue;
        }

        auto guid = input.capture.guids.nodeGuid(handle, input.capture.guids.user);
        PushIssue(dropIssues, AssetDiagnosticCode::PrefabAddedNodeParentMissing,
                  PrefabOverrideEntryKind::Added, PrefabOverrideBodyEntry,
                  guid ? guid.Value() : Guid{}, PrefabIssueNoPath);
    }

    // S1 — G 층 노드를 부모 사슬에 둔 추가 노드는 함께 빠진다(진단).
    const uint32 archetypeNodes = spawnedSet.archetypeNodes;
    Array<uint8> dropped(allocator);
    Array<PrefabSpawnedNode> added(allocator);
    if (!dropped.TryResize(record.added.Size()) || !added.TryReserve(record.added.Size())) {
        return EditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    for (usize index = 0; index < record.added.Size(); ++index) {
        const PrefabAddedNode& entry = spawnedSet.added[index];
        if (entry.kind == PrefabAddedNodeKind::NestedInstance) {
            // 뺄 G 자리만 버린다(남은 층은 spawned R이 낸다 — 자리는 null handle).
            if (record.added[index].node == node) {
                dropped[index] = 1;
                continue;
            }

            (void)added.TryPushBack(record.added[index]);
            continue;
        }

        bool drop = false;
        const uint32 parent = entry.parent;
        if (parent != 0 && parent <= archetypeNodes && parent <= spawnedSet.addresses.Size()) {
            drop = UnderLayer(spawnedSet.addresses[parent - 1].instancePath.View(), node);
        } else if (parent > archetypeNodes && parent - archetypeNodes - 1 < index) {
            drop = dropped[parent - archetypeNodes - 1] != 0;
        }

        if (!drop) {
            (void)added.TryPushBack(record.added[index]);
            continue;
        }

        dropped[index] = 1;
        PushIssue(dropIssues, AssetDiagnosticCode::PrefabAddedNodeParentMissing,
                  PrefabOverrideEntryKind::Added, PrefabOverrideBodyEntry, record.added[index].node,
                  PrefabIssueNoPath);
        if (auto appended = AppendWithInners(world, record.added[index].handle, removed);
            !appended) {
            return EditFail(failure, appended.Error(), asset);
        }
    }

    // S1 — G 층 노드(또는 빠지는 세션 Actor)에 부착한 세션 Actor도 빠진다(5에서 파괴된다).
    const Span<const ObjectHandle> roots = input.capture.addedRoots;
    Array<uint8> rootDropped(allocator);
    Array<ObjectHandle> keptRoots(allocator);
    HashSet<ObjectHandle> removedSet(allocator);
    if (!rootDropped.TryResize(roots.Size()) || !keptRoots.TryReserve(roots.Size())) {
        return EditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    for (const ObjectHandle handle : removed) {
        if (auto marked = removedSet.Add(handle); !marked) {
            return EditFail(failure, marked.Error(), asset);
        }
    }

    for (bool changed = true; changed;) {
        changed = false;
        for (usize index = 0; index < roots.Size(); ++index) {
            if (rootDropped[index] != 0 || roots[index].IsNull()) {
                continue;
            }

            const ObjectHandle parent = AttachParentOf(world, roots[index]);
            if (parent.IsNull() || !removedSet.Contains(parent)) {
                continue;
            }

            rootDropped[index] = 1;
            changed = true;
            const usize before = removed.Size();
            if (auto appended = AppendWithInners(world, roots[index], removed); !appended) {
                return EditFail(failure, appended.Error(), asset);
            }

            for (usize at = before; at < removed.Size(); ++at) {
                if (auto marked = removedSet.Add(removed[at]); !marked) {
                    return EditFail(failure, marked.Error(), asset);
                }
            }

            auto guid = input.capture.guids.nodeGuid(roots[index], input.capture.guids.user);
            PushIssue(dropIssues, AssetDiagnosticCode::PrefabAddedNodeParentMissing,
                      PrefabOverrideEntryKind::Added, PrefabOverrideBodyEntry,
                      guid ? guid.Value() : Guid{}, PrefabIssueNoPath);
        }
    }

    for (usize index = 0; index < roots.Size(); ++index) {
        if (rootDropped[index] == 0) {
            (void)keptRoots.TryPushBack(roots[index]);
        }
    }

    // 수집 → P'(항목 값 그대로의 instanceGuid·prefab·baseRevision·transform).
    PrefabPlacement placement(allocator);
    placement.instanceGuid = record.instanceGuid;
    placement.baseRevision = record.resolvedRevision;
    placement.transform = record.transform;
    if (auto assigned = placement.prefab.TryAssign(record.asset, StringView()); !assigned) {
        return EditFail(failure, assigned.Error(), asset);
    }

    PrefabCollectInput collect;
    collect.instanceGuid = record.instanceGuid;
    collect.nodes = nodes.View();
    collect.added = added.View();
    collect.addedRoots = keptRoots.View();
    collect.guids = input.capture.guids;
    collect.explicitOverrides = input.capture.explicitOverrides;
    collect.spawned = layers.IsEmpty() ? nullptr : &remaining;
    collect.removed = removed.View();
    // 층 빼기 다시 수집은 고아·검토 항목을 옮기지 않는다(뺀 층 안 주소는 경로 머리 규칙에 걸린다 —
    // Docs/Design/Prefab 16.15절, 공용 다시 spawn 부품 PF7a2에서 다룬다). 잃는 수를 알린다.
    if (!record.unapplied.IsEmpty()) {
        Log::Warning(LogPrefabNestedEdit,
                     "Prefab {Prefab} instance {Instance} drops {Count} unapplied override entries "
                     "while removing nested instance {Layer}",
                     asset.value, record.instanceGuid, record.unapplied.Size(), node);
    }

    Array<PrefabOverrideIssue> nextIssues(allocator);
    if (auto collected = CollectPrefabOverrides(*prepared.prefabs, *next, collect,
                                                placement.overrides, &nextIssues, failure);
        !collected) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} could not record the instance without nested instance "
                   "{Layer}: {Error}",
                   asset.value, node, ErrorCodeName(collected.Error()));
        return EditFail(failure, collected.Error(), asset);
    }

    // 새 상태의 진단은 P' 수집 진단과 S1 진단이다(S Capture 진단은 되돌릴 때만).
    if (!nextIssues.TryAppend(dropIssues.View())) {
        return EditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    return PrefabNestedEditAccess::Respawn(session, input, prepared, next, placement,
                                           nextIssues.View(), failure);
}

} // namespace rocks
