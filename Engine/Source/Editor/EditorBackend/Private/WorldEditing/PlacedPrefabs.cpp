#include <EditorBackend/WorldEditing/PlacedPrefabs.h>

#include "DeleteRecorded.h"
#include "PlacedPrefabLookup.h"
#include "PlacedPrefabRecord.h"
#include "ReservedRecord.h"
#include "StructuralEntry.h"

#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabPlacementSupply.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <World/LevelTransform.h>
#include <World/World.h>

namespace rocks::editor {

using detail::EnterStructural;
using detail::FindPlacedPrefabServices;
using detail::PlacedPrefabRecord;
using detail::PlacedPrefabServices;
using detail::PlacedPrefabTarget;
using detail::ReservedRecord;

namespace {

// 놓기 한 번이다.
class PlaceRun {
public:
    PlaceRun(TransactionHistory& history, World& world, ObjectHandle level,
             const PlacedPrefabServices& services) noexcept
        : history_(history), world_(world), level_(level), services_(services),
          reservation_(history) {
    }

    // Level의 값을 읽고 기록할 준비를 한다. record가 거짓이면 기록하지 않는다.
    Result<void> Prepare(bool record) noexcept;
    // 하나를 놓는다. 실패하면 refusal에 까닭을 둔다.
    Result<void> Place(const PrefabPlace& place, Guid& key, PlacedPrefabRefusal& refusal) noexcept;
    Result<void> Finish(usize count) noexcept;

    void Discard() noexcept {
        record_->Discard();
        history_.NoteUnrecorded();
    }

private:
    TransactionHistory& history_;
    World& world_;
    ObjectHandle level_;
    PlacedPrefabServices services_;
    ReservedRecord reservation_;
    UniquePtr<PlacedPrefabRecord> record_;
    Guid levelGuid_;
    Transform levelTransform_{};
    bool recording_ = false;
};

Result<void> PlaceRun::Prepare(bool record) noexcept {
    auto guid = world_.GetLevelInstanceGuid(level_);
    if (!guid) {
        return Result<void>::Failure(guid.Error());
    }

    auto transform = world_.GetLevelTransform(level_);
    if (!transform) {
        return Result<void>::Failure(transform.Error());
    }

    levelGuid_ = guid.Value();
    levelTransform_ = transform.Value();
    recording_ = record;
    if (record) {
        if (auto reserved = reservation_.Reserve(); !reserved) {
            return reserved;
        }
    }

    Allocator& allocator = history_.GetAllocator();
    auto made = UniquePtr<PlacedPrefabRecord>::TryMake(allocator, allocator, world_, services_,
                                                       PlacedPrefabRecord::Kind::Place);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    record_ = Move(made.Value());
    return Result<void>::Success();
}

// 펼치기 실패의 까닭이다. asset은 놓으려던 prefab이다.
PlacedPrefabRefusal RefusalOf(ErrorCode error, const AssetDiagnostic& diagnostic,
                              AssetId asset) noexcept {
    switch (error) {
    case ErrorCode::OutOfMemory:
        return PlacedPrefabRefusal::None;
    case ErrorCode::TypeMismatch:
        return diagnostic.asset == asset && diagnostic.related == AssetId{}
                   ? PlacedPrefabRefusal::NotPrefab
                   : PlacedPrefabRefusal::BrokenPrefab;
    case ErrorCode::NotFound:
        // 기준이나 중첩 prefab이 없는 것은 깨진 prefab이다.
        return diagnostic.asset == asset && diagnostic.related == AssetId{}
                   ? PlacedPrefabRefusal::MissingPrefab
                   : PlacedPrefabRefusal::BrokenPrefab;
    default:
        return PlacedPrefabRefusal::BrokenPrefab;
    }
}

Result<void> PlaceRun::Place(const PrefabPlace& place, Guid& key,
                             PlacedPrefabRefusal& refusal) noexcept {
    refusal = CheckPrefabPlace(world_, level_, place.prefab);
    if (refusal != PlacedPrefabRefusal::None) {
        return Result<void>::Failure(refusal == PlacedPrefabRefusal::NotPrefab
                                         ? ErrorCode::TypeMismatch
                                         : ErrorCode::NotFound);
    }

    // 지금 원형의 revision을 적어야 펼칠 때 바뀐 배치로 보지 않는다.
    const PrefabPlacementArchetypes& archetypes = services_.placements->Archetypes();
    AssetDiagnostic diagnostic;
    auto source = archetypes.resolve(place.prefab, &diagnostic, archetypes.user);
    if (!source) {
        refusal = RefusalOf(source.Error(), diagnostic, place.prefab);
        return Result<void>::Failure(source.Error());
    }

    auto guid = TryNewGuid();
    if (!guid) {
        return Result<void>::Failure(guid.Error());
    }

    PrefabPlacement placement(history_.GetAllocator());
    placement.instanceGuid = guid.Value();
    if (source.Value().archetype.Get() != nullptr) {
        placement.baseRevision = source.Value().archetype->ResolvedRevision();
    }

    if (auto assigned = placement.prefab.TryAssign(place.prefab, StringView()); !assigned) {
        return assigned;
    }

    // 배치 기록은 레벨 좌표다. 펼치기가 성분마다 정확히 거꾸로 씌우므로 World 자리는 그대로다.
    placement.transform = IsIdentityLevelTransform(levelTransform_)
                              ? place.transform
                              : RemoveLevelTransformFrom(levelTransform_, place.transform,
                                                         LevelTransformParts::All());
    key = PrefabInstanceKey(levelGuid_, placement.instanceGuid);
    // 펼치기 전에 더한다. 펼친 뒤에는 실패할 것이 없어야 한다.
    if (auto added = record_->Add(PlacedPrefabTarget{key, level_, placement.instanceGuid});
        !added) {
        return added;
    }

    auto spawned =
        SpawnPrefabPlacement(*services_.placements, level_, placement, nullptr, &diagnostic);
    if (!spawned) {
        refusal = RefusalOf(spawned.Error(), diagnostic, place.prefab);
        return Result<void>::Failure(spawned.Error());
    }

    return Result<void>::Success();
}

Result<void> PlaceRun::Finish(usize count) noexcept {
    if (!recording_) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(RocksStrata 40장 40.17절 2).
        if (!history_.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "{Count} prefab(s) were placed outside a transaction; they cannot be "
                         "undone",
                         count);
        }

        history_.MarkPackages(Span<const ObjectHandle>(&level_, 1));
        history_.NoteUnrecorded();
        return Result<void>::Success();
    }

    if (auto described = record_->Prepare(); !described) {
        Discard();
        return described;
    }

    // 기록부가 받지 않은 단계는 step에 남는다.
    PlacedPrefabRecord& record = *record_;
    UniquePtr<StructuralStep> step = Move(record_);
    if (auto recorded = reservation_.Record(step); !recorded) {
        Log::Warning(LogEditorBackend,
                     "Placing {Count} prefab(s) could not be recorded ({Error}); they are removed",
                     count, ErrorCodeName(recorded.Error()));
        record.Discard();
        history_.NoteUnrecorded();
        return recorded;
    }

    return Result<void>::Success();
}

bool IsReadOnly(TransactionHistory& history, ObjectHandle level) noexcept {
    PackageDirtyState state;
    return history.FindPackageState(level, state) && state.readOnly;
}

PlacedPrefab Describe(const PrefabInstanceRecord& record) noexcept {
    PlacedPrefab placed;
    placed.key = record.key;
    placed.prefab = record.asset;
    placed.transform = record.transform;
#if ROCKS_WITH_EDITOR_DATA
    placed.folder = record.folderId;
#endif
    return placed;
}

} // namespace

PlacedPrefabRefusal CheckPrefabPlace(const World& world, ObjectHandle level,
                                     AssetId prefab) noexcept {
    if (!FindPlacedPrefabServices(world).IsValid() || world.Kind() != WorldKind::Editor ||
        !world.HasLevel(level)) {
        return PlacedPrefabRefusal::NoService;
    }

    if (prefab == AssetId{}) {
        return PlacedPrefabRefusal::MissingPrefab;
    }

    const PrefabPlacementSupply* supply = world.GetSubsystem<PrefabSubsystem>()->Supply();
    if (supply == nullptr) {
        return PlacedPrefabRefusal::None;
    }

    auto checked = supply->Check(prefab);
    if (checked) {
        return PlacedPrefabRefusal::None;
    }

    return checked.Error() == ErrorCode::TypeMismatch ? PlacedPrefabRefusal::NotPrefab
                                                      : PlacedPrefabRefusal::MissingPrefab;
}

Result<void> PlacePrefabsRecorded(TransactionHistory& history, World& world, ObjectHandle level,
                                  Span<const PrefabPlace> places, Span<Guid> placed,
                                  PlacedPrefabFailure* failure) noexcept {
    PlacedPrefabFailure local;
    PlacedPrefabFailure& out = failure != nullptr ? *failure : local;
    out = PlacedPrefabFailure{};
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    if (places.IsEmpty() || placed.Size() != places.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < places.Size(); ++index) {
        if (!places[index].transform.IsValid()) {
            out.index = index;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto usable = world.CheckPlacementLevel(level); !usable) {
        return usable;
    }

    const PlacedPrefabServices services = FindPlacedPrefabServices(world);
    if (!services.IsValid()) {
        out.refusal = PlacedPrefabRefusal::NoService;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (IsReadOnly(history, level)) {
        out.refusal = PlacedPrefabRefusal::ReadOnlyLevel;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Allocator& allocator = history.GetAllocator();
    Array<PrefabInstanceId> tracked(allocator);
    if (auto listed = services.prefabs->CollectInstances(level, tracked); !listed) {
        return listed;
    }

    const usize used = tracked.Size() + services.placements->FailedCount(level);
    if (used > MaxPrefabPlacementsPerLevel || places.Size() > MaxPrefabPlacementsPerLevel - used) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Array<Guid> keys(allocator);
    if (auto sized = keys.TryResize(places.Size()); !sized) {
        return sized;
    }

    PlaceRun run(history, world, level, services);
    if (auto prepared = run.Prepare(entered.Value()); !prepared) {
        return prepared;
    }

    for (usize index = 0; index < places.Size(); ++index) {
        PlacedPrefabRefusal refusal = PlacedPrefabRefusal::None;
        if (auto made = run.Place(places[index], keys[index], refusal); !made) {
            out = PlacedPrefabFailure{index, refusal};
            run.Discard();
            return made;
        }
    }

    if (auto finished = run.Finish(places.Size()); !finished) {
        return finished;
    }

    for (usize index = 0; index < keys.Size(); ++index) {
        placed[index] = keys[index];
    }

    return Result<void>::Success();
}

PlacedPrefab FindPlacedPrefab(const World& world, ObjectHandle actor) noexcept {
    const PlacedPrefabServices services = FindPlacedPrefabServices(world);
    if (!services.IsValid()) {
        return PlacedPrefab{};
    }

    const PrefabInstanceRecord* record =
        services.prefabs->FindInstance(services.prefabs->InstanceOf(actor));
    return record != nullptr ? Describe(*record) : PlacedPrefab{};
}

Result<void> ListPlacedPrefabs(const World& world, ObjectHandle level,
                               Array<PlacedPrefab>& out) noexcept {
    auto levelTransform = world.GetLevelTransform(level);
    if (!levelTransform) {
        return Result<void>::Failure(levelTransform.Error());
    }

    const PlacedPrefabServices services = FindPlacedPrefabServices(world);
    if (!services.IsValid()) {
        return Result<void>::Success();
    }

    Array<PrefabInstanceId> tracked(out.GetAllocator());
    if (auto listed = services.prefabs->CollectInstances(level, tracked); !listed) {
        return listed;
    }

    Array<detail::KeptPlacedPrefab> kept(out.GetAllocator());
    if (auto listed = detail::AppendKeptPlacements(world, *services.placements, level, kept);
        !listed) {
        return listed;
    }

    if (auto reserved = out.TryReserve(out.Size() + tracked.Size() + kept.Size()); !reserved) {
        return reserved;
    }

    for (const PrefabInstanceId id : tracked) {
        const PrefabInstanceRecord* record = services.prefabs->FindInstance(id);
        if (record != nullptr) {
            (void)out.TryPushBack(Describe(*record)); // 예약했다
        }
    }

    const bool moved = !IsIdentityLevelTransform(levelTransform.Value());
    for (const detail::KeptPlacedPrefab& entry : kept) {
        PlacedPrefab placed;
        placed.key = entry.target.key;
        placed.prefab = entry.prefab;
        placed.transform = moved ? ApplyLevelTransformTo(levelTransform.Value(), entry.transform,
                                                         LevelTransformParts::All())
                                 : entry.transform;
        placed.folder = entry.folder;
        placed.expanded = false;
        (void)out.TryPushBack(placed);
    }

    return Result<void>::Success();
}

Result<void> AppendPlacedActors(const World& world, const Guid& key,
                                Array<ObjectHandle>& out) noexcept {
    const PlacedPrefabServices services = FindPlacedPrefabServices(world);
    if (!services.IsValid()) {
        return Result<void>::Success();
    }

    const PrefabInstanceId id = services.prefabs->FindInstanceByGuid(key);
    const PrefabInstanceRecord* record = services.prefabs->FindInstance(id);
    return record != nullptr ? detail::AppendInstanceActors(world, id, *record, out)
                             : Result<void>::Success();
}

Result<void> RemovePlacedPrefabsRecorded(TransactionHistory& history, World& world,
                                         Span<const Guid> keys) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    if (keys.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 회수를 할 수 없으면 지운 노드가 회수 대기로 남는다. 쓰기 전에 거부한다.
    if (auto collectable = world.Objects().CheckCollectSafepoint(world.Access()); !collectable) {
        return collectable;
    }

    const PlacedPrefabServices services = FindPlacedPrefabServices(world);
    if (!services.IsValid()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Array<PlacedPrefabTarget> targets(history.GetAllocator());
    if (auto found = detail::FindPlacedTargets(world, services, keys, targets); !found) {
        return found;
    }

    for (const PlacedPrefabTarget& target : targets) {
        if (IsReadOnly(history, target.level)) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    if (entered.Value()) {
        return detail::DeleteRecorded(history, world, {}, detail::SubtreeRecord::Roots::Actor,
                                      targets.View());
    }

    // 기록 없는 편집 구간 안이면 알리지 않는다(RocksStrata 40장 40.17절 2).
    if (!history.IsUnrecordedOpen()) {
        Log::Warning(LogEditorBackend,
                     "{Count} prefab instance(s) were deleted outside a transaction; they cannot "
                     "be undone",
                     targets.Size());
    }

    auto removed = detail::RemovePlacedUnrecorded(history, world, targets.View());
    history.RefreshAllPins();
    history.NoteUnrecorded();
    return removed;
}

} // namespace rocks::editor
