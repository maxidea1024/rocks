#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 레벨 배치 기록(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절)이다: Level::placements의 원소
// 타입별 hook 표, 편입 뒤 펼치기, 저장 직전 다시 만들기. 배치 hook이 도는 동안에는 배치 API를
// 모두 Busy로 막는다(표·원소 위치·hook 수명이 호출 사이에 바뀌지 않게).
namespace rocks {

namespace level_placements {

// 배치 원소의 타입이다(빈 원소는 빈 TypeId).
TypeId ElementType(const InstancedStruct<>& element) noexcept {
    return element.IsEmpty() ? TypeId{} : element.Type().Id();
}

// 타입별 원소 수다(경고 하나에 묶는다).
struct TypeCount {
    TypeId type;
    usize count = 0;
};

// types에 type을 GuidLess 순서로 한 번만 넣는다(배치 원소 타입 수는 작다 — 선형 삽입).
Result<void> InsertSorted(Array<TypeId>& types, const TypeId& type) noexcept {
    usize at = 0;
    while (at < types.Size() && GuidLess(types[at], type)) {
        ++at;
    }

    if (at < types.Size() && types[at] == type) {
        return Result<void>::Success();
    }

    return types.TryInsert(type, at);
}

// 배치 hook 실행 구간 표지다(깊이가 0이 아니면 배치 API가 Busy).
struct HookDepthScope {
    explicit HookDepthScope(uint32& value) noexcept : depth(value) {
        ++depth;
    }

    ~HookDepthScope() {
        --depth;
    }

    HookDepthScope(const HookDepthScope&) = delete;
    HookDepthScope& operator=(const HookDepthScope&) = delete;

    uint32& depth;
};

} // namespace level_placements

Result<Guid> World::GetLevelInstanceGuid(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<Guid>::Failure(ErrorCode::StaleHandle);
    }

    return Result<Guid>::Success(record->instanceGuid);
}

Result<void> World::CheckPlacementLevel(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record->pendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    return Result<void>::Success();
}

Result<uint32> World::GetUnkeptLevelPlacements(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<uint32>::Failure(ErrorCode::StaleHandle);
    }

    return Result<uint32>::Success(record->unkeptPlacements);
}

Result<void> World::SetLevelPlacements(ObjectHandle level,
                                       Array<InstancedStruct<>>&& placements) noexcept {
    if (placementHookDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto assigned = AssignLevelPlacements(level, Move(placements)); !assigned) {
        return assigned;
    }

    // 호출자가 기록을 통째로 정했다 — 보관 못 한 표지는 더 뜻이 없다.
    if (LevelRecord* record = FindLevelRecord(level); record != nullptr) {
        record->unkeptPlacements = 0;
    }

    return Result<void>::Success();
}

Result<void> World::AssignLevelPlacements(ObjectHandle level,
                                          Array<InstancedStruct<>>&& placements) noexcept {
    if (auto checked = CheckPlacementLevel(level); !checked) {
        return checked;
    }

    if (placements.Size() > MaxLevelPlacements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 원소는 참조를 담지 않는다: 직접 대입은 Registry 참조 기록(GC 간선·클러스터)을 지나지 않는다.
    for (const InstancedStruct<>& element : placements) {
        if (element.IsEmpty() || element.View().ContainsStrongReference() ||
            element.View().ContainsWeakReference()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // Level 배열의 allocator(Registry 객체 allocator)로 복제해 바꾼다 — 호출자 allocator가 Level
    // 수명과 GC 메모리 집계에 끼지 않게. 변경 통지·dirty는 내지 않는다(배치 기록은 펼친 인스턴스
    // 상태의 사본 — 14.7절). 복제 실패면 Level은 그대로다.
    auto replaced = With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
        Allocator& target = owner.placements_.GetAllocator();
        Array<InstancedStruct<>> copy(target);
        if (auto reserved = copy.TryReserve(placements.Size()); !reserved) {
            return reserved;
        }

        for (const InstancedStruct<>& element : placements) {
            auto cloned = element.TryClone(target);
            if (!cloned) {
                return Result<void>::Failure(cloned.Error());
            }

            (void)copy.TryPushBack(Move(cloned.Value()));
        }

        owner.placements_ = Move(copy);
        return Result<void>::Success();
    });
    if (!replaced) {
        return replaced;
    }

    placements.Clear();
    return Result<void>::Success();
}

Result<void> World::BindLevelPlacementHooks(TypeId elementType,
                                            const LevelPlacementHooks& hooks) noexcept {
    if (state_ == WorldState::TearingDown || state_ == WorldState::Destroyed) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (placementHookDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (elementType == TypeId{} || hooks.spawn == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PlacementHookEntry& entry : placementHooks_) {
        if (entry.type == elementType) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (placementHooks_.Size() >= MaxLevelPlacementHookTypes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return placementHooks_.TryPushBack(PlacementHookEntry{elementType, hooks});
}

Result<void> World::UnbindLevelPlacementHooks(TypeId elementType) noexcept {
    if (placementHookDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize index = 0; index < placementHooks_.Size(); ++index) {
        if (placementHooks_[index].type == elementType) {
            return placementHooks_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

LevelPlacementMember World::GetPlacementMember(ObjectHandle actor) noexcept {
    for (const PlacementHookEntry& entry : placementHooks_) {
        if (entry.hooks.memberOf == nullptr) {
            continue;
        }

        const LevelPlacementMember member = entry.hooks.memberOf(*this, actor, entry.hooks.user);
        if (member.instance != Guid{}) {
            return member;
        }
    }

    return LevelPlacementMember{};
}

usize World::PlacementCount(ObjectHandle level) noexcept {
    usize count = 0;
    (void)With<Level>(level,
                      [&](Level& owner) noexcept { count = owner.placements_.Size(); });
    return count;
}

Result<uint32> World::SpawnLevelPlacements(ObjectHandle level) noexcept {
    if (placementHookDepth_ != 0) {
        return Result<uint32>::Failure(ErrorCode::Busy);
    }

    if (auto checked = CheckPlacementLevel(level); !checked) {
        return Result<uint32>::Failure(checked.Error());
    }

    const uint32 batches = RosterBatchCount(level);
    ErrorCode firstError = ErrorCode::None;
    const auto fail = [&](ErrorCode error, usize placements) noexcept {
        NoteRosterPlacements(level, batches, placements, error);
        return Result<uint32>::Failure(error);
    };

    // 원소 타입을 먼저 읽는다(hook이 Level을 빌리고 World 구조를 바꾼다 — 배치 기록은 hook 동안
    // 바뀌지 않는다).
    Array<TypeId> types(allocator_);
    auto read = With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
        if (auto reserved = types.TryReserve(owner.placements_.Size()); !reserved) {
            return reserved;
        }

        for (const InstancedStruct<>& element : owner.placements_) {
            (void)types.TryPushBack(level_placements::ElementType(element));
        }

        return Result<void>::Success();
    });
    if (!read) {
        return fail(read.Error(), PlacementCount(level));
    }

    if (types.IsEmpty()) {
        // 펼칠 원소가 없다 — 보관 못 한 표지도 없다(마지막 펼치기의 결과로 덮는다).
        if (LevelRecord* record = FindLevelRecord(level); record != nullptr) {
            record->unkeptPlacements = 0;
        }

        return Result<uint32>::Success(0);
    }

    Array<uint8> handled(allocator_);
    Array<uint32> elements(allocator_);
    if (!handled.TryResize(types.Size()) || !elements.TryReserve(types.Size())) {
        return fail(ErrorCode::OutOfMemory, types.Size());
    }

    LogContextScope context("World", Name());
    usize failed = 0;
    // sync가 묶인 타입의 hook이 통째로 실패한 원소 수다(LevelPlacementHooks::sync 계약 — 어느
    // 원소를 보관했는지 알 수 없어 Save 목적 sync를 거부한다).
    usize unkept = 0;
    {
        // 표는 hook 동안 바뀌지 않는다(Bind·Unbind가 Busy).
        level_placements::HookDepthScope depth(placementHookDepth_);
        for (const PlacementHookEntry& entry : placementHooks_) {
            elements.Clear();
            for (usize index = 0; index < types.Size(); ++index) {
                if (types[index] == entry.type) {
                    (void)elements.TryPushBack(static_cast<uint32>(index));
                    handled[index] = 1;
                }
            }

            if (elements.IsEmpty()) {
                continue;
            }

            // 앞 hook이 Level을 파괴 요청했으면 남은 원소를 펼치지 않는다.
            if (auto alive = CheckPlacementLevel(level); !alive) {
                Log::Warning(LogWorld,
                             "Level slot {Level} went away while its placements were expanded; "
                             "{Count} placements of type {Type} are not expanded ({Error})",
                             level.slot, elements.Size(), entry.type, alive.Error());
                failed += elements.Size();
                unkept += entry.hooks.sync != nullptr ? elements.Size() : 0;
                continue;
            }

            auto spawned = entry.hooks.spawn(*this, level, elements.View(), entry.hooks.user);
            if (!spawned) {
                Log::Error(LogWorld,
                           "Level slot {Level} placements of type {Type} could not be expanded "
                           "({Count} placements): {Error}",
                           level.slot, entry.type, elements.Size(), spawned.Error());
                firstError = firstError == ErrorCode::None ? spawned.Error() : firstError;
                failed += elements.Size();
                unkept += entry.hooks.sync != nullptr ? elements.Size() : 0;
                continue;
            }

            if (spawned.Value() > elements.Size()) {
                Log::Error(LogWorld,
                           "Level placement hook for type {Type} reported {Failed} failures for "
                           "{Count} placements; counting all as failed",
                           entry.type, spawned.Value(), elements.Size());
                failed += elements.Size();
                unkept += entry.hooks.sync != nullptr ? elements.Size() : 0;
                continue;
            }

            failed += spawned.Value();
        }
    }

    // 마지막 펼치기의 결과로 덮는다(Level이 hook 동안 사라졌으면 기록도 없다).
    if (LevelRecord* record = FindLevelRecord(level); record != nullptr) {
        record->unkeptPlacements = static_cast<uint32>(unkept);
    }

    // 묶인 hook이 없는 타입도 명단에서 빠진다. hook은 하나하나의 까닭을 알리지 않는다.
    const bool allHandled = !handled.Contains(uint8{0});
    if (failed != 0 || !allHandled) {
        NoteRosterPlacements(level, batches, types.Size(),
                             firstError != ErrorCode::None ? firstError
                                                           : ErrorCode::DependencyFailed);
    }

    // 묶인 hook이 없는 타입(빈 원소 포함)은 타입마다 경고 하나로 알리고 실패로 센다.
    Array<level_placements::TypeCount> missing(allocator_);
    for (usize index = 0; index < types.Size(); ++index) {
        if (handled[index] != 0) {
            continue;
        }

        ++failed;
        bool counted = false;
        for (level_placements::TypeCount& entry : missing) {
            if (entry.type == types[index]) {
                ++entry.count;
                counted = true;
                break;
            }
        }

        if (!counted && !missing.TryPushBack(level_placements::TypeCount{types[index], 1})) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const level_placements::TypeCount& entry : missing) {
        Log::Warning(LogWorld,
                     "Level slot {Level} has {Count} placements of type {Type} but no placement "
                     "hook is bound; they are not expanded ({Code})",
                     level.slot, entry.count, entry.type, DiagLevelPlacementHookMissing);
    }

    return Result<uint32>::Success(static_cast<uint32>(failed));
}

Result<void> World::SyncLevelPlacements(ObjectHandle level,
                                        LevelPlacementSyncPurpose purpose) noexcept {
    if (placementHookDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto checked = CheckPlacementLevel(level); !checked) {
        return checked;
    }

    // sync가 묶인 타입이 없으면 배치 기록은 로드한 값 그대로다.
    bool anySync = false;
    for (const PlacementHookEntry& entry : placementHooks_) {
        anySync = anySync || entry.hooks.sync != nullptr;
    }

    if (!anySync) {
        return Result<void>::Success();
    }

    // sync가 묶인 hook이 통째로 실패한 Level은 어느 원소가 보관됐는지 몰라 저장하지 않는다.
    if (purpose == LevelPlacementSyncPurpose::Save) {
        const LevelRecord* record = FindLevelRecord(level);
        if (record != nullptr && record->unkeptPlacements != 0) {
            LogContextScope context("World", Name());
            Log::Error(LogWorld,
                       "Level slot {Level} has {Count} placements whose spawn hook failed as a "
                       "whole; refusing to sync them for save",
                       level.slot, record->unkeptPlacements);
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }
    }

    // 결과 타입 순서(TypeId 순): 지금 원소의 타입과 sync가 묶인 타입.
    Array<TypeId> types(allocator_);
    usize emptyElements = 0;
    auto listed = With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
        for (const InstancedStruct<>& element : owner.placements_) {
            if (element.IsEmpty()) {
                ++emptyElements;
                continue;
            }

            if (auto inserted = level_placements::InsertSorted(types, element.Type().Id());
                !inserted) {
                return inserted;
            }
        }

        return Result<void>::Success();
    });
    if (!listed) {
        return listed;
    }

    for (const PlacementHookEntry& entry : placementHooks_) {
        if (entry.hooks.sync == nullptr) {
            continue;
        }

        if (auto inserted = level_placements::InsertSorted(types, entry.type); !inserted) {
            return inserted;
        }
    }

    LogContextScope context("World", Name());
    // 빈 원소는 아무 배치도 나타내지 않아 버린다(원인 로그).
    if (emptyElements != 0) {
        Log::Warning(LogWorld,
                     "Level slot {Level} has {Count} empty placements; dropping them on sync "
                     "({Code})",
                     level.slot, emptyElements, DiagLevelPlacementEmptyDropped);
    }

    Array<InstancedStruct<>> out(allocator_);
    {
        level_placements::HookDepthScope depth(placementHookDepth_);
        for (const TypeId& type : types) {
            const PlacementHookEntry* hook = nullptr;
            for (const PlacementHookEntry& entry : placementHooks_) {
                if (entry.type == type && entry.hooks.sync != nullptr) {
                    hook = &entry;
                    break;
                }
            }

            if (hook != nullptr) {
                // 앞 hook이 Level을 파괴 요청했으면 저장할 Level이 없다.
                if (auto alive = CheckPlacementLevel(level); !alive) {
                    return alive;
                }

                const usize before = out.Size();
                if (auto synced = hook->hooks.sync(*this, level, purpose, out, hook->hooks.user);
                    !synced) {
                    return synced;
                }

                for (usize index = before; index < out.Size(); ++index) {
                    if (level_placements::ElementType(out[index]) != type) {
                        Log::Error(LogWorld,
                                   "Level placement sync hook for type {Type} produced an element "
                                   "of another type or an empty element",
                                   type);
                        return Result<void>::Failure(ErrorCode::InvalidArgument);
                    }
                }

                continue;
            }

            // sync 없는 타입은 앞 원소를 그 순서 그대로 옮겨 적는다.
            auto copied = With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
                for (const InstancedStruct<>& element : owner.placements_) {
                    if (level_placements::ElementType(element) != type) {
                        continue;
                    }

                    auto copy = element.TryClone(allocator_);
                    if (!copy) {
                        return Result<void>::Failure(copy.Error());
                    }

                    if (auto pushed = out.TryPushBack(Move(copy.Value())); !pushed) {
                        return pushed;
                    }
                }

                return Result<void>::Success();
            });
            if (!copied) {
                return copied;
            }
        }
    }

    return AssignLevelPlacements(level, Move(out));
}

} // namespace rocks
