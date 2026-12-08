#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 레벨 배치 기록(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절)이다: Level::placements의 원소
// 타입별 hook 표, 편입 뒤 펼치기, 저장 직전 다시 만들기.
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

Result<void> World::SetLevelPlacements(ObjectHandle level,
                                       Array<InstancedStruct<>>&& placements) noexcept {
    if (auto checked = CheckPlacementLevel(level); !checked) {
        return checked;
    }

    if (placements.Size() > MaxLevelPlacements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (const InstancedStruct<>& element : placements) {
        if (element.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 변경 통지·dirty 없이 바꾼다(배치 기록은 펼친 인스턴스 상태의 사본 — 14.7절).
    return With<Level>(level, [&](Level& owner) noexcept { owner.placements_ = Move(placements); });
}

Result<void> World::BindLevelPlacementHooks(TypeId elementType,
                                            const LevelPlacementHooks& hooks) noexcept {
    if (state_ == WorldState::TearingDown || state_ == WorldState::Destroyed) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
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
    for (usize index = 0; index < placementHooks_.Size(); ++index) {
        if (placementHooks_[index].type == elementType) {
            return placementHooks_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<uint32> World::SpawnLevelPlacements(ObjectHandle level) noexcept {
    if (auto checked = CheckPlacementLevel(level); !checked) {
        return Result<uint32>::Failure(checked.Error());
    }

    // 원소 타입을 먼저 읽는다(hook이 Level을 빌리고 World 구조를 바꾼다).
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
        return Result<uint32>::Failure(read.Error());
    }

    if (types.IsEmpty()) {
        return Result<uint32>::Success(0);
    }

    // hook이 묶음을 풀 수 있으므로 표 사본으로 돈다.
    Array<PlacementHookEntry> hooks(allocator_);
    Array<uint8> handled(allocator_);
    Array<uint32> elements(allocator_);
    if (!hooks.TryReserve(placementHooks_.Size()) || !handled.TryResize(types.Size()) ||
        !elements.TryReserve(types.Size())) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PlacementHookEntry& entry : placementHooks_) {
        (void)hooks.TryPushBack(entry);
    }

    LogContextScope context("World", Name());
    usize failed = 0;
    for (const PlacementHookEntry& entry : hooks) {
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

        auto spawned = entry.hooks.spawn(*this, level, elements.View(), entry.hooks.user);
        if (!spawned) {
            Log::Error(LogWorld,
                       "Level slot {Level} placements of type {Type} could not be expanded "
                       "({Count} placements): {Error}",
                       level.slot, entry.type, elements.Size(), spawned.Error());
            failed += elements.Size();
            continue;
        }

        if (spawned.Value() > elements.Size()) {
            Log::Error(LogWorld,
                       "Level placement hook for type {Type} reported {Failed} failures for "
                       "{Count} placements; counting all as failed",
                       entry.type, spawned.Value(), elements.Size());
            failed += elements.Size();
            continue;
        }

        failed += spawned.Value();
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

Result<void> World::SyncLevelPlacements(ObjectHandle level) noexcept {
    if (auto checked = CheckPlacementLevel(level); !checked) {
        return checked;
    }

    // sync가 묶인 타입이 없으면 배치 기록은 로드한 값 그대로다.
    Array<PlacementHookEntry> hooks(allocator_);
    for (const PlacementHookEntry& entry : placementHooks_) {
        if (entry.hooks.sync != nullptr && !hooks.TryPushBack(entry)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (hooks.IsEmpty()) {
        return Result<void>::Success();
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

    for (const PlacementHookEntry& entry : hooks) {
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
                     level.slot, emptyElements, DiagLevelPlacementHookMissing);
    }

    Array<InstancedStruct<>> out(allocator_);
    for (const TypeId& type : types) {
        const PlacementHookEntry* hook = nullptr;
        for (const PlacementHookEntry& entry : hooks) {
            if (entry.type == type) {
                hook = &entry;
                break;
            }
        }

        if (hook != nullptr) {
            const usize before = out.Size();
            if (auto synced = hook->hooks.sync(*this, level, out, hook->hooks.user); !synced) {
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

                auto copy = element.TryClone(*element.GetAllocator());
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

    return SetLevelPlacements(level, Move(out));
}

} // namespace rocks
