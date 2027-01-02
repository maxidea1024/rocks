#include "WorldInternal.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Object/ObjectSlotHold.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>

// Actor의 Level 목록 옮기기다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.3절 — prefab Unpack은
// 실행 중 생성 목록에서 영속 목록으로, 그 undo는 거꾸로 옮긴다). prefab 인스턴스의 Actor를 한꺼번에
// 없애는 길(16.45.17절)도 여기 있다.
namespace rocks {

Result<void> World::MoveActorsToList(Span<const ObjectHandle> actors, ActorAdoptList list,
                                     uint32 ledgerEntry, uint32 ledgerInstance) noexcept {
    if (Kind() != WorldKind::Editor) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!CanMutate()) {
        return Result<void>::Failure(state_ == WorldState::Created ? ErrorCode::InvalidArgument
                                                                   : ErrorCode::ShuttingDown);
    }

    if (hookDepth_ != 0 || inTick_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto allowed = CheckEditorButtonChange("Moving actors between level lists"); !allowed) {
        return allowed;
    }

    const bool toSpawned = list == ActorAdoptList::Spawned;
    if (actors.IsEmpty() || (!toSpawned && ledgerEntry != 0) ||
        (ledgerEntry == 0 && ledgerInstance != 0) ||
        (ledgerEntry != 0 && ledgerRelease_ == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // --- 검사·준비(바꾸지 않는다 — 할당은 여기서 끝낸다) ---
    HashSet<ObjectHandle> seen(allocator_);
    Array<uint32> positions(allocator_);
    if (auto reserved = seen.Reserve(actors.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = positions.TryReserve(actors.Size()); !reserved) {
        return reserved;
    }

    ObjectHandle level;
    for (const ObjectHandle actor : actors) {
        const ActorRecord* record = FindActorRecord(actor);
        if (record == nullptr) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (record->state == ActorState::PendingDestroy) {
            return Result<void>::Failure(ErrorCode::Destroyed);
        }

        if (level.IsNull()) {
            level = record->level;
        }

        if (record->level != level || record->spawnedList == toSpawned) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto inserted = seen.Add(actor);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() != InsertOutcome::Inserted) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        (void)positions.TryPushBack(record->levelPosition);
    }

    const LevelRecord* levelRecord = FindLevelRecord(level);
    if (levelRecord == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (levelRecord->pendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    // --- 새 목록 끝에 붙인다(실패하면 붙인 것을 뗀다 — 떼기는 할당하지 않는다) ---
    usize firstPosition = 0;
    usize appended = 0;
    auto added = With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
        ObjectRefArray<Actor>& target = toSpawned ? owner.spawnedActors_ : owner.actors_;
        firstPosition = target.Size();
        for (const ObjectHandle actor : actors) {
            if (auto pushed = objects_.AddReference(Access(), level, target, actor); !pushed) {
                return pushed;
            }

            ++appended;
        }

        return Result<void>::Success();
    });
    if (!added) {
        auto removed = With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
            ObjectRefArray<Actor>& target = toSpawned ? owner.spawnedActors_ : owner.actors_;
            for (; appended > 0; --appended) {
                if (auto erased =
                        objects_.RemoveReferenceAt(Access(), level, target, target.Size() - 1);
                    !erased) {
                    return erased;
                }
            }

            return Result<void>::Success();
        });
        if (!removed) {
            platform::Fatal("Actor list move could not undo its Level list append");
        }

        return Result<void>::Failure(added.Error());
    }

    // --- 옛 목록에서 순서를 지켜 뗀다(뒤 위치부터 — 앞 위치가 밀리지 않게) ---
    positions.Sort([](uint32 left, uint32 right) noexcept { return left > right; });
    auto detached = With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
        ObjectRefArray<Actor>& source = toSpawned ? owner.actors_ : owner.spawnedActors_;
        for (const uint32 position : positions) {
            if (auto erased = objects_.RemoveReferenceAt(Access(), level, source, position);
                !erased) {
                return erased;
            }
        }

        // 남은 원소의 위치를 다시 매긴다(뗀 자리 뒤가 당겨졌다).
        for (usize index = 0; index < source.Size(); ++index) {
            ActorRecord* shifted = FindActorRecord(source[index]);
            if (shifted == nullptr) {
                platform::Fatal("Level array holds an actor without a record");
            }

            shifted->levelPosition = static_cast<uint32>(index);
        }

        return Result<void>::Success();
    });
    if (!detached) {
        // 검사한 위치의 떼기는 실패하지 않는다(할당하지 않고 World Registry에는 관찰자가 없다).
        platform::Fatal("Actor list move could not detach actors from their Level list");
    }

    // --- 레코드 ---
    for (usize index = 0; index < actors.Size(); ++index) {
        ActorRecord& record = *FindActorRecord(actors[index]);
        record.spawnedList = toSpawned;
        record.levelPosition = static_cast<uint32>(firstPosition + index);
        record.ledgerEntry = ledgerEntry;
        record.ledgerInstance = ledgerInstance;
    }

    return Result<void>::Success();
}

Result<void> World::RetagActorLedgers(Span<const ActorLedgerRetag> retags) noexcept {
    if (Kind() != WorldKind::Editor) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!CanMutate()) {
        return Result<void>::Failure(state_ == WorldState::Created ? ErrorCode::InvalidArgument
                                                                   : ErrorCode::ShuttingDown);
    }

    if (hookDepth_ != 0 || inTick_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (retags.IsEmpty() || ledgerRelease_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // --- 검사(바꾸지 않고 할당하지 않는다) ---
    // 중복은 레코드 표지로 찾는다. 앞 marked개는 표지를 세웠으니 실패하면 내리고 돌아간다.
    size_t marked = 0;
    const auto clearMarks = [&]() noexcept {
        for (size_t index = 0; index < marked; ++index) {
            FindActorRecord(retags[index].actor)->retagMark = false;
        }
    };

    for (const ActorLedgerRetag& retag : retags) {
        ErrorCode rejected = ErrorCode::None;
        ActorRecord* record = FindActorRecord(retag.actor);
        if (retag.ledgerEntry == 0) {
            rejected = ErrorCode::InvalidArgument;
        } else if (record == nullptr) {
            rejected = ErrorCode::StaleHandle;
        } else if (record->state == ActorState::PendingDestroy) {
            rejected = ErrorCode::Destroyed;
        } else if (!record->spawnedList || record->ledgerEntry == 0 || record->retagMark) {
            // 실행 중 생성 목록에서 이미 장부 칸을 가진 Actor만 바꾼다(장부 밖 Actor를 장부에
            // 넣지 않는다 — 그 길은 MoveActorsToList다). 표지가 서 있으면 중복이다.
            rejected = ErrorCode::InvalidArgument;
        }

        if (rejected != ErrorCode::None) {
            clearMarks();
            return Result<void>::Failure(rejected);
        }

        record->retagMark = true;
        ++marked;
    }

    // --- 바꾸기(실패하지 않는다) ---
    for (const ActorLedgerRetag& retag : retags) {
        ActorRecord& record = *FindActorRecord(retag.actor);
        record.ledgerEntry = retag.ledgerEntry;
        record.ledgerInstance = retag.ledgerInstance;
        record.retagMark = false;
    }

    return Result<void>::Success();
}

Result<void> World::DestroyActors(Span<const ObjectHandle> actors, ObjectSlotHold& hold) noexcept {
    if (Kind() != WorldKind::Editor) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!CanMutate()) {
        return Result<void>::Failure(state_ == WorldState::Created ? ErrorCode::InvalidArgument
                                                                   : ErrorCode::ShuttingDown);
    }

    if (hookDepth_ != 0 || inTick_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto allowed = CheckEditorButtonChange("Destroying actors"); !allowed) {
        return allowed;
    }

    if (scriptEntryDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (actors.IsEmpty() || !hold.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // --- 검사·준비(바꾸지 않는다) ---
    ObjectAccessScope scope(Access());
    HashSet<ObjectHandle> seen(allocator_);
    if (auto reserved = seen.Reserve(actors.Size()); !reserved) {
        return reserved;
    }

    Array<ObjectHandle> nodes(allocator_);
    for (const ObjectHandle actor : actors) {
        const ActorRecord* record = FindActorRecord(actor);
        if (record == nullptr) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (record->state == ActorState::PendingDestroy || IsProtectedWorldSettings(actor)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (IsProtectedLevelScript(actor)) {
            return RejectLevelScriptDestroy(actor);
        }

        auto inserted = seen.Add(actor);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() != InsertOutcome::Inserted) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto collected = CollectSubtree(actor, nodes); !collected) {
            return collected;
        }
    }

    // 실패하면 held가 소멸하며 등록을 지운다.
    auto held = objects_.HoldSlots(Access(), nodes.View());
    if (!held) {
        return Result<void>::Failure(held.Error());
    }

    // --- 없애기(실패하지 않는다 — 대기 목록의 자리는 Actor를 만들 때 잡았다) ---
    for (const ObjectHandle actor : actors) {
        if (auto destroyed = DestroyActorFor(actor, EndPlayReason::Destroyed); !destroyed) {
            platform::Fatal("World could not destroy an actor of a checked group");
        }

        ActorRecord& record = *FindActorRecord(actor);
        record.discardOnDestroy = true;
        record.ledgerEntry = 0;
        record.ledgerInstance = 0;
    }

    hold = Move(held.Value());
    return Result<void>::Success();
}

} // namespace rocks
