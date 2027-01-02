#include <Base/Compiler.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Optional.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabResolve.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/LevelTransform.h>
#include <World/World.h>

// 레벨 배치 기록의 Prefab 몫이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e2).
namespace rocks {

namespace prefab_level_placements {

constexpr LogCategory LogPrefabPlacement{"Prefab"};

TypeId PlacementType() noexcept {
    return GeneratedType<PrefabPlacement>::Id();
}

bool IsEmptySet(const PrefabOverrideSet& set) noexcept {
    return set.addresses.IsEmpty() && set.values.IsEmpty() && set.keys.IsEmpty() &&
           set.added.IsEmpty() && set.removed.IsEmpty() && set.typeVersions.IsEmpty();
}

bool HasNestedInstance(const PrefabOverrideSet& set) noexcept {
    for (const PrefabAddedNode& node : set.added) {
        if (node.kind == PrefabAddedNodeKind::NestedInstance) {
            return true;
        }
    }

    return false;
}

// 편집기에서만 쓰는 필드를 옮긴다(에디터 데이터를 뺀 빌드에는 없다).
Result<void> CopyPlacementEditorData([[maybe_unused]] const PrefabPlacement& value,
                                     [[maybe_unused]] PrefabPlacement& out) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    out.folderId = value.folderId;
    return out.label.TryAssign(value.label.View());
#else
    return Result<void>::Success();
#endif
}

Result<void> CopyPlacementValue(const PrefabPlacement& value, PrefabPlacement& out) noexcept {
    out.instanceGuid = value.instanceGuid;
    out.levelInstanceGuid = value.levelInstanceGuid;
    if (auto assigned = out.prefab.TryAssign(value.prefab); !assigned) {
        return assigned;
    }

    out.baseRevision = value.baseRevision;
    out.transform = value.transform;
    if (auto copied = CopyPlacementEditorData(value, out); !copied) {
        return copied;
    }

    out.layerRevisions.Clear();
    out.entityFrame.Clear();
    if (!out.layerRevisions.TryAppend(value.layerRevisions.View()) ||
        !out.entityFrame.TryAppend(value.entityFrame.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return CopyPrefabOverrideSet(value.overrides, out.overrides);
}

// level의 index 원소(PrefabPlacement)를 out에 옮겨 적는다(Level 읽기 범위 밖에서 spawn한다 —
// 편입이 Level을 바꾼다).
Result<void> CopyPlacement(World& world, ObjectHandle level, uint32 index,
                           PrefabPlacement& out) noexcept {
    return world.With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
        Span<const InstancedStruct<>> placements = owner.Placements();
        if (index >= placements.Size()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const PrefabPlacement* value = placements[index].Get<PrefabPlacement>();
        if (value == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return CopyPlacementValue(*value, out);
    });
}

// 깊이 칸을 범위 동안 올려 둔다(이른 return에도 내린다).
class DepthScope {
public:
    explicit DepthScope(uint32& depth) noexcept : depth_(depth) {
        ++depth_;
    }

    ~DepthScope() {
        --depth_;
    }

    DepthScope(const DepthScope&) = delete;
    DepthScope& operator=(const DepthScope&) = delete;

private:
    uint32& depth_;
};

} // namespace prefab_level_placements

struct PrefabLevelPlacementsAccess {
    static PrefabPlacementStats& Stats(PrefabLevelPlacements& placements) noexcept {
        return placements.stats_;
    }

    static uint32& Spawning(PrefabLevelPlacements& placements) noexcept {
        return placements.spawning_;
    }

    // RetryFailedPrefabPlacements 본체다(16.6a절).
    static Result<uint32> Retry(PrefabLevelPlacements& placements, ObjectHandle level) noexcept {
        // 파괴 대기 Level에는 다시 펼치지 않는다(배치 API와 같은 검사).
        if (auto checked = placements.Prefabs().GetWorld().CheckPlacementLevel(level); !checked) {
            return Result<uint32>::Failure(checked.Error());
        }

        placements.PruneFailed();
        // SpawnPrefabPlacement는 배치 hook을 부르지 않으므로 보관 표가 그 사이에 바뀌지 않는다 —
        // KeepFailed가 이 안에서 불리면 Fatal로 막는다(retrying_).
        prefab_level_placements::DepthScope retrying(placements.retrying_);
        auto& failed = placements.failed_;
        uint32 remaining = 0;
        usize at = 0;
        while (at < failed.Size()) {
            if (failed[at].level != level) {
                ++at;
                continue;
            }

            const PrefabPlacement& placement = *failed[at].element.Get<PrefabPlacement>();
            AssetDiagnostic diagnostic;
            auto spawned = SpawnPrefabPlacement(placements, level, placement, nullptr, &diagnostic);
            if (!spawned) {
                Log::Error(prefab_level_placements::LogPrefabPlacement,
                           "Prefab {Prefab} placement {Instance} in level slot {Level} was still "
                           "not expanded ({Error}, {Code}, PrefabPlacementSpawnFailed)",
                           placement.prefab.asset.value, placement.instanceGuid, level.slot,
                           ErrorCodeName(spawned.Error()), AssetDiagnosticName(diagnostic.code));
                ++remaining;
                ++at;
                continue;
            }

            auto removed = failed.TryRemoveAt(at);
            (void)removed;
        }

        // 배치가 없어 비워 둔 참조를 잇는다(16.45.16절). 실패해도 보관한 행은 남아 저장된다.
        if (auto restored = placements.Prefabs().GetWorld().RestoreKeptReferences(level);
            !restored) {
            Log::Error(prefab_level_placements::LogPrefabPlacement,
                       "Level slot {Level} references to prefab nodes could not be restored "
                       "({Error})",
                       level.slot, ErrorCodeName(restored.Error()));
        }

        return Result<uint32>::Success(remaining);
    }
};

Result<UniquePtr<PrefabLevelPlacements>>
PrefabLevelPlacements::Create(Allocator& allocator, PrefabWorld& prefabs,
                              const PrefabPlacementArchetypes& archetypes) noexcept {
    using Out = UniquePtr<PrefabLevelPlacements>;
    if (archetypes.resolve == nullptr) {
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    auto made =
        UniquePtr<PrefabLevelPlacements>::TryMake(allocator, allocator, prefabs, archetypes);
    if (!made) {
        return Result<Out>::Failure(made.Error());
    }

    LevelPlacementHooks hooks;
    hooks.spawn = &PrefabLevelPlacements::OnSpawn;
    hooks.sync = &PrefabLevelPlacements::OnSync;
    hooks.memberOf = &PrefabLevelPlacements::OnMemberOf;
    hooks.user = made.Value().Get();
    if (auto bound = prefabs.GetWorld().BindLevelPlacementHooks(
            prefab_level_placements::PlacementType(), hooks);
        !bound) {
        return Result<Out>::Failure(bound.Error());
    }

    made.Value()->bound_ = true;
    return made;
}

PrefabLevelPlacements::PrefabLevelPlacements(Allocator& allocator, PrefabWorld& prefabs,
                                             const PrefabPlacementArchetypes& archetypes) noexcept
    : allocator_(allocator), prefabs_(&prefabs), archetypes_(archetypes), failed_(allocator) {
}

PrefabLevelPlacements::~PrefabLevelPlacements() {
    if (sync_.sync != nullptr) {
        // sync 몫의 주인(PrefabPlacementSync)이 해제된 서비스에 ClearSync하게 된다.
        Log::Error(prefab_level_placements::LogPrefabPlacement,
                   "PrefabLevelPlacements was destroyed while a sync hook was still set; destroy "
                   "the PrefabPlacementSync first");
        platform::Fatal("PrefabLevelPlacements destroyed before its sync hook owner");
    }

    if (!bound_) {
        return;
    }

    if (auto unbound = prefabs_->GetWorld().UnbindLevelPlacementHooks(
            prefab_level_placements::PlacementType());
        !unbound) {
        // 묶음이 남으면 hook 표가 해제된 객체를 가리킨다(조용히 넘기지 않는다).
        Log::Error(prefab_level_placements::LogPrefabPlacement,
                   "PrefabLevelPlacements could not unbind its level placement hooks ({Error}); it "
                   "must not be destroyed inside a placement hook",
                   ErrorCodeName(unbound.Error()));
        platform::Fatal("PrefabLevelPlacements destroyed while its placement hooks stay bound");
    }
}

LevelPlacementMember PrefabLevelPlacements::OnMemberOf(World& world, ObjectHandle actor,
                                                       void* user) noexcept {
    PrefabWorld& prefabs = *static_cast<PrefabLevelPlacements*>(user)->prefabs_;
    const PrefabInstanceId id = prefabs.InstanceOf(actor);
    const PrefabInstanceRecord* record = prefabs.FindInstance(id);
    if (record == nullptr) {
        return LevelPlacementMember{};
    }

    LevelPlacementMember member;
    member.instance = record->instanceGuid;
    // 원형 순서로 처음 살아 있고 쿠킹에 남는 Actor다(지운 Actor는 추적 표에 없다 — 보통 첫
    // 원소에서 멈춘다).
    for (const ObjectHandle candidate : record->actors) {
        if (candidate.IsNull() || !(prefabs.InstanceOf(candidate) == id)) {
            continue;
        }

        auto type = world.Objects().AcquireType(world.Access(), candidate);
        if (type && !HasFlag(type.Value().Schema().flags, TypeFlags::EditorOnly)) {
            member.first = candidate == actor;
            break;
        }
    }

    return member;
}

Result<void>
PrefabLevelPlacements::ReplaceArchetypes(const PrefabPlacementArchetypes& archetypes) noexcept {
    if (archetypes.resolve == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PruneFailed();
    if (spawning_ != 0 || syncing_ != 0 || retrying_ != 0 || !failed_.IsEmpty() ||
        prefabs_->InstanceCount() != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    archetypes_ = archetypes;
    return Result<void>::Success();
}

Result<void> PrefabLevelPlacements::SetSync(const PrefabPlacementSyncHook& hook) noexcept {
    if (hook.sync == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (syncing_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (sync_.sync != nullptr) {
        // 앞 몫을 덮으면 그 주인의 소멸이 새 몫을 지운다.
        Log::Error(
            prefab_level_placements::LogPrefabPlacement,
            "PrefabLevelPlacements already has a sync hook; clear it before setting another");
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    sync_ = hook;
    return Result<void>::Success();
}

void PrefabLevelPlacements::ClearSync(const void* user) noexcept {
    if (syncing_ != 0) {
        Log::Error(prefab_level_placements::LogPrefabPlacement,
                   "PrefabLevelPlacements sync hook was cleared while it was running");
        platform::Fatal("PrefabLevelPlacements::ClearSync inside the sync hook");
    }

    if (sync_.sync == nullptr || sync_.user != user) {
        Log::Error(prefab_level_placements::LogPrefabPlacement,
                   "PrefabLevelPlacements sync hook was cleared by a caller that does not own it");
        platform::Fatal("PrefabLevelPlacements::ClearSync by a non-owner");
    }

    sync_ = PrefabPlacementSyncHook{};
}

Result<uint32> PrefabLevelPlacements::OnSpawn(World& world, ObjectHandle level,
                                              Span<const uint32> elements, void* user) noexcept {
    PrefabLevelPlacements& self = *static_cast<PrefabLevelPlacements*>(user);
    prefab_level_placements::DepthScope spawning(self.spawning_);
    uint32 failed = 0;
    // 보관하지 못한 첫 오류다 — 나머지를 펼친 뒤 hook 오류로 돌려준다(World가 Save sync를 거부하고
    // 편집기 열기가 읽기 전용으로 둔다, 16.6a절).
    ErrorCode unkept = ErrorCode::None;
    for (const uint32 index : elements) {
        PrefabPlacement placement(self.allocator_);
        AssetDiagnostic diagnostic;
        ErrorCode error = ErrorCode::None;
        if (auto copied = prefab_level_placements::CopyPlacement(world, level, index, placement);
            !copied) {
            error = copied.Error();
            ++self.stats_.failed;
        } else if (auto spawned =
                       SpawnPrefabPlacement(self, level, placement, nullptr, &diagnostic);
                   !spawned) {
            error = spawned.Error();
        }

        if (error != ErrorCode::None) {
            // 한 배치의 실패는 나머지를 막지 않는다(원인 로그 뒤 센다). 원소는 보관해 저장 sync가
            // 그대로 다시 낸다(16.6a절).
            Log::Error(prefab_level_placements::LogPrefabPlacement,
                       "Prefab {Prefab} placement {Instance} in level slot {Level} was not "
                       "expanded ({Error}, {Code}, PrefabPlacementSpawnFailed)",
                       placement.prefab.asset.value, placement.instanceGuid, level.slot,
                       ErrorCodeName(error), AssetDiagnosticName(diagnostic.code));
            if (auto kept = self.KeepFailed(world, level, index);
                !kept && unkept == ErrorCode::None) {
                unkept = kept.Error();
            }

            ++failed;
        }
    }

    if (unkept != ErrorCode::None) {
        return Result<uint32>::Failure(unkept);
    }

    return Result<uint32>::Success(failed);
}

bool PrefabLevelPlacements::LevelAlive(ObjectHandle level) const noexcept {
    return prefabs_->GetWorld().GetLevelAsset(level).IsOk();
}

namespace prefab_level_placements {

// Level 레코드가 없어진 항목을 순서를 지켜 지운다.
template <class Entry, class Alive>
void PruneByLevel(Array<Entry>& entries, Alive alive) noexcept {
    usize kept = 0;
    for (usize at = 0; at < entries.Size(); ++at) {
        if (!alive(entries[at].level)) {
            continue;
        }

        if (kept != at) {
            entries[kept] = Move(entries[at]);
        }

        ++kept;
    }

    if (kept != entries.Size()) {
        auto removed = entries.TryRemoveAt(kept, entries.Size() - kept);
        (void)removed;
    }
}

} // namespace prefab_level_placements

void PrefabLevelPlacements::PruneFailed() noexcept {
    const auto alive = [this](ObjectHandle level) noexcept { return LevelAlive(level); };
    prefab_level_placements::PruneByLevel(failed_, alive);
}

void PrefabLevelPlacements::BeginKeep() noexcept {
    if (retrying_ != 0) {
        Log::Error(prefab_level_placements::LogPrefabPlacement,
                   "Prefab placement keeping ran inside RetryFailedPrefabPlacements; the retried "
                   "placement it holds would move");
        platform::Fatal("PrefabLevelPlacements keeping inside a retry");
    }

    PruneFailed();
}

Result<void> PrefabLevelPlacements::InsertFailed(FailedPlacement&& entry) noexcept {
    // 같은 instanceGuid 뒤(upper bound)에 넣는다 — 비었거나 같은 Guid의 다른 원소도 따로 남고 같은
    // Guid끼리는 넣은 순서다(spawn hook이 원소를 오름차순으로 넘긴다).
    usize at = 0;
    while (at < failed_.Size() && !GuidLess(entry.instanceGuid, failed_[at].instanceGuid)) {
        ++at;
    }

    return failed_.TryInsert(Move(entry), at);
}

Result<void> PrefabLevelPlacements::KeepPlacement(ObjectHandle level,
                                                  const PrefabPlacement& placement) noexcept {
    BeginKeep();
    if (!LevelAlive(level)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    FailedPlacement entry;
    entry.level = level;
    entry.instanceGuid = placement.instanceGuid;
    TypeRegistry& types = prefabs_->GetWorld().Objects().Types();
    if (auto emplaced = entry.element.Emplace<PrefabPlacement>(types, allocator_); !emplaced) {
        return emplaced;
    }

    PrefabPlacement& copy = *entry.element.Get<PrefabPlacement>();
    copy.instanceGuid = placement.instanceGuid;
    copy.levelInstanceGuid = placement.levelInstanceGuid;
    copy.baseRevision = placement.baseRevision;
    copy.transform = placement.transform;
    if (!copy.layerRevisions.TryAppend(placement.layerRevisions.View()) ||
        !copy.entityFrame.TryAppend(placement.entityFrame.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto assigned = copy.prefab.TryAssign(placement.prefab.asset, StringView()); !assigned) {
        return assigned;
    }

    if (auto copied = CopyPrefabOverrideSet(placement.overrides, copy.overrides); !copied) {
        return copied;
    }

    if (auto copied = prefab_level_placements::CopyPlacementEditorData(placement, copy); !copied) {
        return copied;
    }

    return InsertFailed(Move(entry));
}

Result<void> PrefabLevelPlacements::TakeKept(ObjectHandle level, const Guid& instanceGuid,
                                             InstancedStruct<>& out) noexcept {
    BeginKeep();
    if (!LevelAlive(level)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    for (usize at = 0; at < failed_.Size(); ++at) {
        if (failed_[at].level == level && failed_[at].instanceGuid == instanceGuid) {
            out = Move(failed_[at].element);
            return failed_.TryRemoveAt(at);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> PrefabLevelPlacements::ReturnKept(ObjectHandle level,
                                               InstancedStruct<>& element) noexcept {
    BeginKeep();
    if (!LevelAlive(level)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // 옮기기 전에 자리를 마련한다(실패하면 element가 그대로 남는다).
    if (auto reserved = failed_.TryReserve(failed_.Size() + 1); !reserved) {
        return reserved;
    }

    FailedPlacement entry;
    entry.level = level;
    entry.instanceGuid = placement->instanceGuid;
    usize at = 0;
    while (at < failed_.Size() && GuidLess(failed_[at].instanceGuid, entry.instanceGuid)) {
        ++at;
    }

    entry.element = Move(element);
    element = InstancedStruct<>();
    return failed_.TryInsert(Move(entry), at);
}

Result<void> PrefabLevelPlacements::KeepFailed(World& world, ObjectHandle level,
                                               uint32 index) noexcept {
    BeginKeep();
    FailedPlacement entry;
    entry.level = level;
    auto cloned = world.With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
        Span<const InstancedStruct<>> placements = owner.Placements();
        if (index >= placements.Size()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const PrefabPlacement* value = placements[index].Get<PrefabPlacement>();
        if (value == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        auto copy = placements[index].TryClone(allocator_);
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        entry.instanceGuid = value->instanceGuid;
        entry.element = Move(copy.Value());
        return Result<void>::Success();
    });
    ErrorCode error = cloned ? ErrorCode::None : cloned.Error();
    if (error == ErrorCode::None) {
        if (auto inserted = InsertFailed(Move(entry)); !inserted) {
            error = inserted.Error();
        }
    }

    if (error == ErrorCode::None) {
        return Result<void>::Success();
    }

    // 사본이 없으면 저장 sync가 이 원소를 낼 수 없다 — hook 오류로 World가 Save sync를 거부한다.
    Log::Error(
        prefab_level_placements::LogPrefabPlacement,
        "Prefab placement element {Index} in level slot {Level} could not be kept ({Error}); "
        "saving the level is refused until it is reopened",
        index, level.slot, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

uint32 PrefabLevelPlacements::FailedCount(ObjectHandle level) const noexcept {
    if (!LevelAlive(level)) {
        return 0;
    }

    uint32 count = 0;
    for (const FailedPlacement& entry : failed_) {
        if (entry.level == level) {
            ++count;
        }
    }

    return count;
}

Result<void> PrefabLevelPlacements::CollectFailed(ObjectHandle level,
                                                  Array<InstancedStruct<>>& out) const noexcept {
    if (!LevelAlive(level)) {
        return Result<void>::Success();
    }

    Array<InstancedStruct<>> copies(allocator_);
    for (const FailedPlacement& entry : failed_) {
        if (entry.level != level) {
            continue;
        }

        auto copy = entry.element.TryClone(allocator_);
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        if (auto pushed = copies.TryPushBack(Move(copy.Value())); !pushed) {
            return pushed;
        }
    }

    if (!out.TryReserve(out.Size() + copies.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (InstancedStruct<>& element : copies) {
        if (auto pushed = out.TryPushBack(Move(element)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabLevelPlacements::OnSync(World& world, ObjectHandle level,
                                           LevelPlacementSyncPurpose purpose,
                                           Array<InstancedStruct<>>& out, void* user) noexcept {
    PrefabLevelPlacements& self = *static_cast<PrefabLevelPlacements*>(user);
    if (self.sync_.sync != nullptr) {
        prefab_level_placements::DepthScope syncing(self.syncing_);
        return self.sync_.sync(self, level, purpose, out, self.sync_.user);
    }

    // sync 몫이 없으면(게임 World) 배치 기록을 그대로 둔다. 지역 목록을 다 만든 뒤 옮긴다(실패하면
    // out 그대로).
    Array<InstancedStruct<>> copies(self.allocator_);
    auto copied = world.With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
        for (const InstancedStruct<>& element : owner.Placements()) {
            if (element.Get<PrefabPlacement>() == nullptr) {
                continue;
            }

            auto copy = element.TryClone(self.allocator_);
            if (!copy) {
                return Result<void>::Failure(copy.Error());
            }

            if (auto pushed = copies.TryPushBack(Move(copy.Value())); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    });
    if (!copied) {
        return copied;
    }

    if (!out.TryReserve(out.Size() + copies.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (InstancedStruct<>& element : copies) {
        if (auto pushed = out.TryPushBack(Move(element)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

namespace prefab_level_placements {

namespace {

// 해석을 마친 원형으로 배치를 추적 spawn한다. lease가 유효하면 그것으로 펼친다.
Result<PrefabInstanceId> SpawnResolved(PrefabLevelPlacements& placements, ObjectHandle level,
                                       const PrefabPlacement& placement,
                                       const SharedPtr<const PrefabArchetype>& archetype,
                                       const AssetLease* lease, Array<PrefabOverrideIssue>* issues,
                                       AssetDiagnostic* failure) noexcept {
    using Out = Result<PrefabInstanceId>;
    // 배치 기록은 레벨 좌표다 — 옮긴 Level이면 레벨 Transform을 곱해 World 좌표에
    // 펼친다(Docs/Design/ Prefab 16.42절 T4 — 펼친 root는 부모가 없어 모든 성분). 인스턴스 기록은
    // 이 World 값이다.
    auto levelTransform = placements.Prefabs().GetWorld().GetLevelTransform(level);
    if (!levelTransform) {
        return Out::Failure(levelTransform.Error());
    }

    SpawnPrefabParams params;
    params.level = level;
    params.transform = IsIdentityLevelTransform(levelTransform.Value())
                           ? placement.transform
                           : ApplyLevelTransformTo(levelTransform.Value(), placement.transform,
                                                   LevelTransformParts::All());
    params.instanceGuid = placement.instanceGuid;
    params.entityFrame = placement.entityFrame.View();
    params.levelInstanceGuid = placement.levelInstanceGuid;
#if ROCKS_WITH_EDITOR_DATA
    params.label = placement.label.View();
    params.folderId = placement.folderId;
#endif
    params.tracked = true;
    params.fromLevel = true;
    params.overrides =
        prefab_level_placements::IsEmptySet(placement.overrides) ? nullptr : &placement.overrides;
    params.issues = issues;
    params.acceptStaleOverrides = placements.Archetypes().acceptStaleOverrides;
    PrefabWorld& prefabs = placements.Prefabs();

    // lease가 있으면(게임 형태) 장부가 사본을 쥐어 상주가 펼친 Actor 수명을 따른다.
    auto spawned = lease != nullptr && lease->IsValid()
                       ? SpawnPrefab(prefabs, *lease, params, failure)
                       : SpawnPrefabArchetype(prefabs, archetype, params, {}, nullptr, failure);
    if (!spawned) {
        return Out::Failure(spawned.Error());
    }

    if (!spawned.Value().instance.IsValid()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    return Out::Success(spawned.Value().instance);
}

} // namespace

} // namespace prefab_level_placements

Result<PrefabInstanceId> SpawnPrefabPlacement(PrefabLevelPlacements& placements, ObjectHandle level,
                                              const PrefabPlacement& given,
                                              Array<PrefabOverrideIssue>* issues,
                                              AssetDiagnostic* failure) noexcept {
    using Out = Result<PrefabInstanceId>;
    PrefabPlacementStats& stats = PrefabLevelPlacementsAccess::Stats(placements);
    prefab_level_placements::DepthScope spawning(PrefabLevelPlacementsAccess::Spawning(placements));
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    // 진단 없는 실패도 failure.error·asset에 담는다(앞 단계가 채운 진단은 그대로 둔다).
    auto fail = [&](ErrorCode error) noexcept {
        ++stats.failed;
        if (failure != nullptr && failure->error == ErrorCode::None) {
            failure->error = error;
            failure->asset = given.prefab.asset;
        }

        return Out::Failure(error);
    };

    // 공급이 배치를 바꾸면 사본에 한다. 부른 쪽의 기록은 저장할 원래 모양이다(16.45.16절).
    const PrefabPlacementArchetypes& archetypes = placements.Archetypes();
    Optional<PrefabPlacement> adapted;
    if (archetypes.adapt != nullptr) {
        adapted.Emplace(placements.GetAllocator());
        if (auto copied = prefab_level_placements::CopyPlacementValue(given, *adapted); !copied) {
            return fail(copied.Error());
        }

        if (auto fitted = archetypes.adapt(*adapted, failure, archetypes.user); !fitted) {
            return fail(fitted.Error());
        }
    }

    const PrefabPlacement& placement = adapted ? *adapted : given;
    auto resolved = ResolvePrefabPlacement(placements, placement, failure);
    if (!resolved) {
        return fail(resolved.Error());
    }

    const SharedPtr<const PrefabArchetype>& archetype = resolved.Value().source.archetype;
    const SharedPtr<const PrefabArchetype>& layered = resolved.Value().layered;

    // Editor 구성은 저장 뒤 바뀐 원형을 Warning 뒤 지금 원형으로 펼친다(14.7절). Cooked 구성은
    // ResolvePrefabPlacement가 쿠킹 키 대조로 이미 거부했다(16.37.3절 B4).
    const bool revisionChanged = archetype->Configuration() == ClassDefaultsConfiguration::Editor &&
                                 archetype->ResolvedRevision() != placement.baseRevision;
    if (revisionChanged) {
        Log::Warning(prefab_level_placements::LogPrefabPlacement,
                     "Prefab {Prefab} placement {Instance} was saved against another revision; "
                     "expanding the current revision (PrefabPlacementRevisionChanged)",
                     placement.prefab.asset.value, placement.instanceGuid);
    }

    auto spawned = prefab_level_placements::SpawnResolved(
        placements, level, placement, layered ? layered : archetype,
        layered ? nullptr : &resolved.Value().source.lease, issues, failure);
    if (!spawned) {
        return fail(spawned.Error());
    }

    ++stats.spawned;
    if (revisionChanged) {
        ++stats.revisionChanged;
    }

    return spawned;
}

Result<PrefabInstanceId> SpawnPrefabPlacementAs(PrefabLevelPlacements& placements,
                                                ObjectHandle level,
                                                const PrefabPlacement& placement,
                                                const SharedPtr<const PrefabArchetype>& archetype,
                                                Array<PrefabOverrideIssue>* issues,
                                                AssetDiagnostic* failure) noexcept {
    using Out = Result<PrefabInstanceId>;
    PrefabPlacementStats& stats = PrefabLevelPlacementsAccess::Stats(placements);
    prefab_level_placements::DepthScope spawning(PrefabLevelPlacementsAccess::Spawning(placements));
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    auto fail = [&](ErrorCode error) noexcept {
        ++stats.failed;
        if (failure != nullptr && failure->error == ErrorCode::None) {
            failure->error = error;
            failure->asset = placement.prefab.asset;
        }

        return Out::Failure(error);
    };

    if (placement.instanceGuid == Guid{} || archetype.Get() == nullptr ||
        !(archetype->Asset() == placement.prefab.asset)) {
        return fail(ErrorCode::InvalidArgument);
    }

    // 게임 형태의 원형은 lease가 상주를 지킨다. 원형만으로 펼치면 놓인 동안 내려갈 수 있다.
    if (archetype->Configuration() != ClassDefaultsConfiguration::Editor) {
        return fail(ErrorCode::Unsupported);
    }

    auto spawned = prefab_level_placements::SpawnResolved(placements, level, placement, archetype,
                                                          nullptr, issues, failure);
    if (!spawned) {
        return fail(spawned.Error());
    }

    ++stats.spawned;
    return spawned;
}

Result<PrefabPlacementResolved> ResolvePrefabPlacement(PrefabLevelPlacements& placements,
                                                       const PrefabPlacement& placement,
                                                       AssetDiagnostic* failure) noexcept {
    using Out = Result<PrefabPlacementResolved>;
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    if (placement.instanceGuid == Guid{} || placement.prefab.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 저장된 파생 틀이 정규형이 아니면 손상이다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md
    // 16.33.2절 O2).
    if (!IsCanonicalPrefabEntityFrame(placement.instanceGuid, placement.entityFrame.View())) {
        Log::Error(prefab_level_placements::LogPrefabPlacement,
                   "Prefab {Prefab} placement {Instance} has a corrupt entity frame",
                   placement.prefab.asset.value, placement.instanceGuid);
        if (failure != nullptr) {
            failure->code = AssetDiagnosticCode::CorruptPackage;
            failure->error = ErrorCode::CorruptData;
            failure->asset = placement.prefab.asset;
        }

        return Out::Failure(ErrorCode::CorruptData);
    }

    const PrefabPlacementArchetypes& archetypes = placements.Archetypes();
    auto source = archetypes.resolve(placement.prefab.asset, failure, archetypes.user);
    if (!source) {
        return Out::Failure(source.Error());
    }

    PrefabPlacementResolved out;
    out.source = Move(source.Value());
    const SharedPtr<const PrefabArchetype>& archetype = out.source.archetype;
    const AssetLease& lease = out.source.lease;
    if (archetype.Get() == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 공급 계약: 원형·lease는 배치 에셋의 것이다(다르면 다른 에셋이 펼쳐진다).
    if (archetype->Asset() != placement.prefab.asset ||
        (lease.IsValid() && lease.Asset() != placement.prefab.asset)) {
        Log::Error(prefab_level_placements::LogPrefabPlacement,
                   "Prefab {Prefab} placement {Instance} was supplied another asset's archetype or "
                   "lease",
                   placement.prefab.asset.value, placement.instanceGuid);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 쿠킹 레벨 배치는 레벨 쿠커가 그 prefab의 쿠킹 키로 맞춘 집합이다(Docs/Design/Prefab/
    // 29-Pf8Cook.ko.md 16.37.3절 B4 — 키가 다르면 빠진 노드 항목 빼기·검사가 다른 원형 기준이다).
    if (archetype->Configuration() == ClassDefaultsConfiguration::Cooked &&
        archetype->ResolvedRevision() != placement.baseRevision) {
        Log::Error(prefab_level_placements::LogPrefabPlacement,
                   "Prefab {Prefab} placement {Instance} was cooked against another revision of "
                   "the prefab; recook the level",
                   placement.prefab.asset.value, placement.instanceGuid);
        if (failure != nullptr) {
            failure->code = AssetDiagnosticCode::PrefabCookedRevisionMismatch;
            failure->error = ErrorCode::Unsupported;
            failure->asset = placement.prefab.asset;
        }

        return Out::Failure(ErrorCode::Unsupported);
    }

    // 추가 중첩이 있는 배치는 층 원형이다(15.29.15절, Cooked는 29-Pf8Cook.ko.md 16.37.3절 B9 4).
    if (!prefab_level_placements::HasNestedInstance(placement.overrides)) {
        return Out::Success(Move(out));
    }

    // 편집기 형태는 상주 lease를 층 원형에 쥐지 않는다(undo·Rebase가 원형을 AssetManager 수명
    // 밖으로 들고 다닐 수 있다 — 15.29.19절 R3, B9 3). 게임 형태는 층 원형이 기준·층 lease를 쥔다.
    const bool gameForm = placements.Prefabs().Assets() != nullptr;
    if (lease.IsValid() && !gameForm) {
        Log::Error(prefab_level_placements::LogPrefabPlacement,
                   "Prefab {Prefab} instance {Instance} adds nested prefab instances, which a "
                   "resident (leased) archetype supply cannot spawn",
                   placement.prefab.asset.value, placement.instanceGuid);
        return Out::Failure(ErrorCode::Unsupported);
    }

    auto made = MakePlacementLayeredArchetype(placements, archetype, placement.overrides,
                                              gameForm ? &out.source.lease : nullptr, failure);
    if (!made) {
        return Out::Failure(made.Error());
    }

    // 쿠킹 레벨 배치의 [G, …] 항목은 레벨 쿠커가 G의 쿠킹 키로 맞춘 것이다(B9 4 — 다르면 빠진 노드
    // 판정이 다른 원형 기준이다).
    if (archetype->Configuration() == ClassDefaultsConfiguration::Cooked) {
        const Span<const PrefabLayeredNested> layers = made.Value()->LayeredNested();
        AssetId mismatched{};
        if (placement.layerRevisions.Size() != layers.Size()) {
            mismatched = placement.prefab.asset;
        } else {
            for (usize index = 0; index < layers.Size() && mismatched.IsNull(); ++index) {
                if (layers[index].archetype->ResolvedRevision() !=
                    placement.layerRevisions[index]) {
                    mismatched = layers[index].prefab;
                }
            }
        }

        if (!mismatched.IsNull()) {
            Log::Error(prefab_level_placements::LogPrefabPlacement,
                       "Prefab {Prefab} placement {Instance} was cooked against another revision "
                       "of its added nested prefab {Nested}; recook the level",
                       placement.prefab.asset.value, placement.instanceGuid, mismatched.value);
            if (failure != nullptr) {
                failure->code = AssetDiagnosticCode::PrefabCookedRevisionMismatch;
                failure->error = ErrorCode::Unsupported;
                failure->asset = mismatched;
            }

            return Out::Failure(ErrorCode::Unsupported);
        }
    }

    out.layered = Move(made.Value());
    return Out::Success(Move(out));
}

Result<uint32> RetryFailedPrefabPlacements(PrefabLevelPlacements& placements,
                                           ObjectHandle level) noexcept {
    return PrefabLevelPlacementsAccess::Retry(placements, level);
}

Result<SharedPtr<const PrefabArchetype>> MakePlacementLayeredArchetype(
    PrefabLevelPlacements& placements, const SharedPtr<const PrefabArchetype>& base,
    const PrefabOverrideSet& set, AssetLease* baseLease, AssetDiagnostic* failure) noexcept {
    using Archetype = SharedPtr<const PrefabArchetype>;
    using Out = Result<Archetype>;
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    const AssetId baseAsset = base.Get() != nullptr ? base->Asset() : AssetId{};
    auto fail = [&](ErrorCode error, AssetId asset) noexcept {
        if (failure != nullptr && failure->error == ErrorCode::None) {
            failure->error = error;
            failure->asset = asset;
        }

        return Out::Failure(error);
    };

    PrefabWorld& prefabs = placements.Prefabs();
    // 게임 형태면 층 원형이 기준·층 lease를 쥔다(B9 3).
    const bool gameForm = prefabs.Assets() != nullptr;
    Array<AssetLease> leases(placements.GetAllocator());

    // NestedInstance 추가 노드 순서로 그 prefab 원형을 공급받는다(같은 prefab은 공급이 같은 원형을
    // 준다 — 다르면 MakePrefabLayeredArchetype이 거부한다).
    Array<Archetype> nested(placements.GetAllocator());
    const PrefabPlacementArchetypes& archetypes = placements.Archetypes();
    for (const PrefabAddedNode& node : set.added) {
        if (node.kind != PrefabAddedNodeKind::NestedInstance) {
            continue;
        }

        const AssetId asset = node.prefab.asset;
        auto source = archetypes.resolve(asset, failure, archetypes.user);
        if (!source) {
            Log::Error(prefab_level_placements::LogPrefabPlacement,
                       "Prefab {Prefab} could not get the archetype of its added nested prefab "
                       "{Nested}: {Error}",
                       baseAsset.value, asset.value, ErrorCodeName(source.Error()));
            return fail(source.Error(), asset);
        }

        Archetype& layer = source.Value().archetype;
        if (layer.Get() == nullptr || layer->Asset() != asset) {
            Log::Error(prefab_level_placements::LogPrefabPlacement,
                       "Prefab {Prefab} was supplied no archetype or another asset's archetype for "
                       "its added nested prefab {Nested}",
                       baseAsset.value, asset.value);
            return fail(ErrorCode::InvalidArgument, asset);
        }

        // 편집기 형태는 상주 lease를 층 원형에 쥐지 않는다(ResolvePrefabPlacement와 같은 거부 —
        // 15.29.19절 R3).
        if (source.Value().lease.IsValid() && !gameForm) {
            Log::Error(
                prefab_level_placements::LogPrefabPlacement,
                "Prefab {Prefab} added nested prefab {Nested} comes from a resident (leased) "
                "archetype supply, which a layered archetype cannot hold",
                baseAsset.value, asset.value);
            return fail(ErrorCode::Unsupported, asset);
        }

        if (!nested.TryPushBack(Move(layer)) ||
            (source.Value().lease.IsValid() && !leases.TryPushBack(Move(source.Value().lease)))) {
            return fail(ErrorCode::OutOfMemory, baseAsset);
        }
    }

    if (gameForm && baseLease != nullptr && baseLease->IsValid()) {
        if (!leases.TryPushBack(Move(*baseLease))) {
            return fail(ErrorCode::OutOfMemory, baseAsset);
        }
    }

    ObjectRegistry& registry = prefabs.GetWorld().Objects();
    return MakePrefabLayeredArchetype(placements.GetAllocator(), registry.Types(), registry.Names(),
                                      base, set, nested.View(), &leases, failure);
}

namespace prefab_level_placements {

Result<PrefabPlacementSource> ResolveResident(AssetId asset, AssetDiagnostic* failure,
                                              void* user) noexcept {
    using Out = Result<PrefabPlacementSource>;
    PrefabWorld& prefabs = *static_cast<PrefabWorld*>(user);
    auto fail = [&](ErrorCode error) noexcept {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->error = error;
            failure->asset = asset;
        }

        return Out::Failure(error);
    };

    AssetManager* assets = prefabs.Assets();
    if (assets == nullptr) {
        return fail(ErrorCode::Unsupported);
    }

    auto lease = assets->AcquireResidentLease(asset);
    if (!lease) {
        if (lease.Error() == ErrorCode::NotReady) {
            Log::Error(LogPrefabPlacement,
                       "Prefab {Prefab} is not resident; level placements expand only prefabs "
                       "that the level holds as hard dependencies (PrefabPlacementNotResident)",
                       asset.value);
        }

        return fail(lease.Error());
    }

    auto archetype = GetLeasedPrefabArchetype(prefabs, lease.Value(), failure);
    if (!archetype) {
        return Out::Failure(archetype.Error());
    }

    PrefabPlacementSource source;
    source.archetype = Move(archetype.Value());
    source.lease = Move(lease.Value());
    return Out::Success(Move(source));
}

} // namespace prefab_level_placements

PrefabPlacementArchetypes MakeResidentPrefabArchetypes(PrefabWorld& prefabs) noexcept {
    PrefabPlacementArchetypes archetypes;
    archetypes.resolve = &prefab_level_placements::ResolveResident;
    archetypes.user = &prefabs;
    return archetypes;
}

} // namespace rocks
