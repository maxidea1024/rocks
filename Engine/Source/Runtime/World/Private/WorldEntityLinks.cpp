#include "LevelReferenceRows.h"
#include "WorldInternal.h"

#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 대상을 기다리는 weak 자리의 연결이다. 편입한 Level의 셀 사이 행(Docs/Design/ScriptRuntime/
// 52-EI4e.ko.md 52.2절 e1-D5–D8)과, 일부만 만든 prefab이 옆의 Actor를 가리키던
// 자리(Docs/Design/GameNetworking 6.59절)를 표에 두고, 대상이 상주할 때마다 채우며, 게임이 바꾼
// 자리는 놓는다.
namespace rocks {

namespace world_entity_links {

bool SameCounts(Span<const uint32> left, Span<const uint32> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace world_entity_links

Result<void> World::SetEntityLinkFilter(EntityLinkFilter filter, void* owner) noexcept {
    if (filter == nullptr) {
        if (entityLinkFilter_ == nullptr || entityLinkFilterOwner_ != owner) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        entityLinkFilter_ = nullptr;
        entityLinkFilterOwner_ = nullptr;
        return Result<void>::Success();
    }

    if (entityLinkFilter_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    entityLinkFilter_ = filter;
    entityLinkFilterOwner_ = owner;
    return Result<void>::Success();
}

Result<void> World::AdoptEntityLinks(ObjectHandle level) noexcept {
    // 배치의 hook이 그 레벨을 지웠을 수 있다.
    LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr || record->pendingDestroy) {
        return Result<void>::Success();
    }

    ObjectAccessScope scope(Access());
    LogContextScope context("World", Name());
    const bool resumed = record->entityLinksUnfinished;
    record->entityLinksUnfinished = false;
    const usize first = entityLinks_.Links().Size();
    Result<void> outcome = TakeEntityLinkRows(level, record->instanceGuid);
    const auto note = [&outcome](Result<void>&& done) noexcept {
        if (outcome && !done) {
            outcome = Move(done);
        }
    };
    // 새 연결은 가리키는 쪽이 이 Level이라 아직 시작 전이다: 통지 없이 채운다(로드 fixup). 이어서
    // 할 때는 이미 시작했으므로 알린다.
    Array<ChangedEntityLink> changed(allocator_);
    for (usize index = resumed ? 0 : first; index < entityLinks_.Links().Size(); ++index) {
        if (entityLinks_.Links()[index].level == level) {
            detail::EntityLink& link = entityLinks_.Links()[index];
            note(FillEntityLinkInto(link,
                                    resumed && TellsEntityLinkOf(link.actor) ? &changed : nullptr));
        }
    }

    if (first != 0 || !entityStandIns_.IsEmpty()) {
        note(FillEntityLinksTo(level, changed));
    }

    record = FindLevelRecord(level);
    if (!outcome && record != nullptr &&
        (outcome.Error() == ErrorCode::OutOfMemory || outcome.Error() == ErrorCode::Busy)) {
        record->entityLinksUnfinished = true;
        entityLinksUnfinished_ = true;
    }

    entityLinks_.Compact();
    NotifyEntityLinks(changed.View());
    return outcome;
}

bool World::TellsEntityLinkOf(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    // 깨우는 동안에는 앞의 hook이 이미 읽었을 수 있다.
    return record == nullptr || record->state != ActorState::Constructed || record->finishing;
}

ObjectHandle World::FindEntityLinkTarget(const Guid& entity) const noexcept {
    const ObjectHandle found = FindActorByEntityId(entity);
    const EntityStandIn* standIn =
        entityStandIns_.IsEmpty() ? nullptr : entityStandIns_.Find(entity);
    if (standIn == nullptr || (!found.IsNull() && found != standIn->hidden)) {
        return found;
    }

    const ActorRecord* record = FindActorRecord(standIn->actor);
    return record != nullptr && record->state != ActorState::PendingDestroy ? standIn->actor
                                                                            : ObjectHandle{};
}

Guid World::FindStandInEntity(ObjectHandle actor) const noexcept {
    Guid entity{};
    if (!entityStandIns_.IsEmpty()) {
        entityStandIns_.ForEach([&](const Guid& key, const EntityStandIn& standIn) noexcept {
            entity = standIn.actor == actor ? key : entity;
        });
    }

    return entity;
}

Result<void> World::ReserveStandIns(const detail::ActorBatch& batch) noexcept {
    for (const Guid& entity : batch.standsFor) {
        if (entity == Guid{} || entityStandIns_.Contains(entity)) {
            continue;
        }

        if (auto added = entityStandIns_.Insert(entity, EntityStandIn{}); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

void World::RecordStandIns(const detail::ActorBatch& batch) noexcept {
    for (usize index = 0; index < batch.standsFor.Size(); ++index) {
        if (EntityStandIn* standIn = entityStandIns_.Find(batch.standsFor[index])) {
            standIn->nextActor = batch.actors[index].handle;
            standIn->nextHidden = FindActorByEntityId(batch.standsFor[index]);
        }
    }
}

void World::StartStandIn(ObjectHandle actor) noexcept {
    if (entityStandIns_.IsEmpty()) {
        return;
    }

    entityStandIns_.ForEach([&](const Guid&, EntityStandIn& standIn) noexcept {
        if (standIn.nextActor == actor) {
            standIn = EntityStandIn{
                .actor = actor, .hidden = standIn.nextHidden, .nextActor = {}, .nextHidden = {}};
        }
    });
}

void World::RetireStandIn(const Guid& entity) noexcept {
    EntityStandIn* standIn = entityStandIns_.IsEmpty() ? nullptr : entityStandIns_.Find(entity);
    if (standIn == nullptr) {
        return;
    }

    const ObjectHandle found = FindActorByEntityId(entity);
    if (found.IsNull() || found == standIn->hidden) {
        return;
    }

    if (found != standIn->nextHidden) {
        (void)entityStandIns_.Erase(entity);
        return;
    }

    // 다음 것은 found를 대신하려고 왔다. 아직 시작하지 않았을 뿐이다.
    standIn->actor = ObjectHandle{};
    standIn->hidden = ObjectHandle{};
}

void World::ForgetStandIns(ObjectHandle actor) noexcept {
    if (entityStandIns_.IsEmpty()) {
        return;
    }

    // 재생성 중에는 옛 Actor의 레코드가 이미 없다. RemapEntityLinks가 옮기고 정리한다.
    for (const RegenerationSlot& slot : regenerationSlots_) {
        if (!slot.released) {
            return;
        }
    }

    EraseStandInsWithout(actor);
}

void World::EraseStandInsWithout(ObjectHandle ending) noexcept {
    const auto remains = [&](ObjectHandle actor) noexcept {
        return actor != ending && FindActorRecord(actor) != nullptr;
    };
    (void)entityStandIns_.EraseIf([&](const Guid&, const EntityStandIn& standIn) noexcept {
        return !remains(standIn.actor) && !remains(standIn.hidden) && !remains(standIn.nextActor);
    });
}

void World::NotifyEntityLinks(Span<const ChangedEntityLink> changed) noexcept {
    // 통지는 표를 다 고친 뒤에 낸다(구독자가 World를 바꿀 수 있다). 다 채우지 못했어도 채운 것은
    // 알린다.
    for (const ChangedEntityLink& link : changed) {
        // 표시가 구독자보다 먼저다. 구독자 안에서 다시 채워 이것을 덮어도 앞의 것은 이미 물어 갔다.
        entityLinkNotice_ = link;
        (void)objects_.NotifyIfTarget(Access(), link.referrer, link.field);
        entityLinkNotice_ = ChangedEntityLink{};
    }
}

bool World::TakeEntityLinkNotice(ObjectHandle object, const Guid& field) noexcept {
    if (object.IsNull() || entityLinkNotice_.referrer != object ||
        entityLinkNotice_.field != field) {
        return false;
    }

    entityLinkNotice_ = ChangedEntityLink{};
    return true;
}

void World::DropActorEntityLinks(ObjectHandle actor, EntityLinkKeeper keeps, void* owner) noexcept {
    ObjectAccessScope scope(Access());
    for (uint32 at = entityLinks_.FirstOf(actor); at != detail::EntityLinkTable::None;) {
        const detail::EntityLink& link = entityLinks_.Links()[at];
        const uint32 next = link.byActor.next;
        at = keeps(owner, *this, link.referrer, link.path.View(), link.entity)
                 ? next
                 : entityLinks_.Remove(at, next);
    }
}

ObjectHandle World::FindActorAround(ObjectHandle object) const noexcept {
    ObjectHandle inside = object;
    while (!inside.IsNull()) {
        if (const ObjectHandle actor = GetOwningActor(inside); !actor.IsNull()) {
            return actor;
        }

        const auto outer = objects_.GetOuter(Access(), inside);
        inside = outer ? outer.Value() : ObjectHandle{};
    }

    return ObjectHandle{};
}

Result<void> World::AddActorEntityLinks(const detail::ActorBatch& batch) noexcept {
    const auto reject = [](const ActorAdoptLink& given, StringView why) noexcept {
        Log::Error(LogWorld,
                   "An adopted actor cannot link object slot {Object} to entity {Entity}: {Why}",
                   given.referrer.slot, given.entity, why);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };
    for (const ActorAdoptLink& given : batch.links) {
        detail::EntityLink link(allocator_);
        link.referrer = given.referrer;
        link.level = batch.level;
        link.actor = FindActorAround(given.referrer);
        const uint32* index = batch.actorSlots.Find(link.actor.slot);
        if (link.actor.IsNull() || index == nullptr || batch.actors[*index].handle != link.actor) {
            return reject(given, "it is not inside an adopted actor");
        }

        if (given.path.IsEmpty() || given.path.Size() > MaxPropertyPathSteps ||
            given.entity == Guid{}) {
            return reject(given, "it has no path or no target");
        }

        link.entity = batch.instanceGuid == Guid{}
                          ? given.entity
                          : DeriveGuid(LevelInstanceEntityDomain, batch.instanceGuid, given.entity);
        if (!link.path.TryAppend(given.path) || !link.subPath.TryAssign(given.subPath)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto read = level_reference_rows::ReadCounts(objects_, Access(), link.referrer,
                                                         link.path.View(), link.counts);
            !read) {
            if (read.Error() == ErrorCode::OutOfMemory) {
                return read;
            }

            return reject(given, "its path cannot be read");
        }

        if (auto added = entityLinks_.Add(Move(link)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void World::FillEntityLinksOf(const detail::ActorBatch& batch) noexcept {
    if (batch.links.IsEmpty()) {
        return;
    }

    for (const detail::BatchActor& actor : batch.actors) {
        for (uint32 at = entityLinks_.FirstOf(actor.handle); at != detail::EntityLinkTable::None;) {
            detail::EntityLink& link = entityLinks_.Links()[at];
            const uint32 next = link.byActor.next;
            if (!FillEntityLinkInto(link, nullptr)) {
                PostponeEntityLinks(link.level);
            }

            at = link.referrer.IsNull() ? entityLinks_.Remove(at, next) : next;
        }
    }
}

void World::FillEntityLinksToActor(ObjectHandle actor) noexcept {
    if (entityLinks_.Links().IsEmpty() && entityStandIns_.IsEmpty()) {
        return;
    }

    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr || record->state == ActorState::PendingDestroy) {
        return;
    }

    // 재생성으로 자리를 채운 것이면 뒤의 RemapEntityLinks가 옮긴다.
    const Guid entity = record->entityId;
    for (const RegenerationSlot& slot : regenerationSlots_) {
        if (!slot.released && slot.entity == entity) {
            return;
        }
    }

    StartStandIn(actor);
    RetireStandIn(entity);
    if (entityLinks_.Links().IsEmpty()) {
        return;
    }

    ObjectAccessScope scope(Access());
    LogContextScope context("World", Name());
    Array<ChangedEntityLink> changed(allocator_);
    for (const Guid& key : {entity, FindStandInEntity(actor)}) {
        if (key == Guid{} || FillEntityLinksToEntity(key, ObjectHandle{}, changed)) {
            continue;
        }

        for (uint32 at = entityLinks_.First(key); at != detail::EntityLinkTable::None;
             at = entityLinks_.Links()[at].byEntity.next) {
            PostponeEntityLinks(entityLinks_.Links()[at].level);
        }
    }

    NotifyEntityLinks(changed.View());
}

void World::PostponeEntityLinks(ObjectHandle level) noexcept {
    if (LevelRecord* record = FindLevelRecord(level)) {
        record->entityLinksUnfinished = true;
        entityLinksUnfinished_ = true;
    }
}

void World::ResumeEntityLinks() noexcept {
    if (!entityLinksUnfinished_) {
        return;
    }

    // 통지를 받은 쪽이 Level을 내릴 수 있어 번호로 돈다. 빠진 것은 다음 Tick에 다시 본다.
    entityLinksUnfinished_ = false;
    for (usize index = 0; index < levels_.Size(); ++index) {
        if (levels_[index].entityLinksUnfinished) {
            (void)AdoptEntityLinks(levels_[index].handle);
        }
    }

    for (const LevelRecord& level : levels_) {
        entityLinksUnfinished_ = entityLinksUnfinished_ || level.entityLinksUnfinished;
    }
}

Result<void> World::TakeEntityLinkRows(ObjectHandle level, const Guid& instance) noexcept {
    Array<LevelEntityLink> rows(allocator_);
    auto taken =
        With<Level>(level, [&](Level& owner) noexcept { rows = Move(owner.entityLinks_); });
    if (!taken) {
        return taken;
    }

    for (usize index = 0; index < rows.Size(); ++index) {
        if (auto added = AddEntityLink(level, instance, rows[index]); !added) {
            if (index != 0) {
                (void)rows.TryRemoveAt(0, index); // 줄이기만 한다
            }

            (void)With<Level>(level,
                              [&](Level& owner) noexcept { owner.entityLinks_ = Move(rows); });
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> World::AddEntityLink(ObjectHandle level, const Guid& instance,
                                  const LevelEntityLink& row) noexcept {
    PathStep steps[MaxPropertyPathSteps];
    const Span<const PathStep> path = level_reference_rows::LoadPath(row.path.View(), steps);
    detail::EntityLink link(allocator_);
    link.referrer = row.referrer.Handle();
    link.level = level;
    link.actor = FindActorAround(link.referrer);
    if (link.referrer.IsNull() || path.IsEmpty() || row.target.IsNull()) {
        // 불러온 저장이 그 Actor를 지웠으면 정상이다. 그 밖은 손상된 행이지만 값은 null이라
        // 안전하다.
        Log::Debug(LogWorld,
                   "Level slot {Level} drops a link to entity {Entity}: it has no "
                   "referrer, path or target",
                   level.slot, row.target.entity);
        return Result<void>::Success();
    }

    link.entity = instance == Guid{}
                      ? row.target.entity
                      : DeriveGuid(LevelInstanceEntityDomain, instance, row.target.entity);
    if (auto copied = link.path.TryAppend(path); !copied) {
        return copied;
    }

    if (auto copied = link.counts.TryAppend(row.counts.View()); !copied) {
        return copied;
    }

    if (auto copied = link.subPath.TryAssign(row.target.subPath.View()); !copied) {
        return copied;
    }

    return entityLinks_.Add(Move(link));
}

Result<void> World::FillEntityLinkInto(detail::EntityLink& link,
                                       Array<ChangedEntityLink>* changed) noexcept {
    // 자리를 먼저 잡는다. 채우고 알리지 못하면 복제가 그 변화를 모른다.
    if (changed != nullptr) {
        if (auto reserved = changed->TryEnsureCapacity(changed->Size() + 1); !reserved) {
            return reserved;
        }
    }

    const ChangedEntityLink row{link.referrer, link.path[0].fieldId};
    const auto filled = FillEntityLink(link);
    if (!filled) {
        return Result<void>::Failure(filled.Error());
    }

    if (filled.Value() && changed != nullptr) {
        (void)changed->TryPushBack(row);
    }

    return Result<void>::Success();
}

Result<bool> World::FillEntityLink(detail::EntityLink& link) noexcept {
    if (link.referrer.IsNull()) {
        return Result<bool>::Success(false);
    }

    const ObjectHandle actor = FindEntityLinkTarget(link.entity);
    const ObjectHandle target =
        actor.IsNull() ? ObjectHandle{} : DescendEntityPath(actor, link.subPath.View());
    // 채울 것이 없으면 그대로 둔다. 답이 아닌 것을 아직 가리키고 있을 때만 비운다.
    if (target.IsNull() && !PointsAtLeftActor(link, actor)) {
        return Result<bool>::Success(false);
    }

    const bool wanted =
        entityLinkFilter_ == nullptr ||
        entityLinkFilter_(entityLinkFilterOwner_, *this, link.referrer, link.path.View());
    auto kept = wanted ? KeepsEntityLink(link) : Result<bool>::Success(false);
    if (!kept) {
        return kept;
    }

    if (!kept.Value()) {
        link.referrer = ObjectHandle{};
        return Result<bool>::Success(false);
    }

    if (link.written == target) {
        return Result<bool>::Success(false);
    }

    const PropertyPath path{link.path.View()};
    // 쓰기도 복제 표시를 세운다. 그것도 연결의 것이다. 이 안에서는 게임 코드가 돌지 않는다.
    entityLinkNotice_ = ChangedEntityLink{link.referrer, link.path[0].fieldId};
    auto restored = PathRestoreWeakReference(objects_, Access(), link.referrer, path, target);
    entityLinkNotice_ = ChangedEntityLink{};
    if (!restored) {
        // Busy는 저장하느라 잡고 있는 객체다. 읽을 수는 있어 KeepsEntityLink는 지나온다.
        if (restored.Error() == ErrorCode::OutOfMemory || restored.Error() == ErrorCode::Busy) {
            return Result<bool>::Failure(restored.Error());
        }

        // 저장한 뒤 필드의 타입이 바뀐 경우 등이다.
        WarnEntityLink(link.referrer, link.path.View(), link.entity, restored.Error());
        link.referrer = ObjectHandle{};
        return Result<bool>::Success(false);
    }

    link.written = target;
    return Result<bool>::Success(true);
}

bool World::PointsAtLeftActor(const detail::EntityLink& link, ObjectHandle actor) const noexcept {
    // 대신하는 것이 있었던 적이 없으면 답이 비었다고 앞의 것이 틀린 것이 아니다.
    if (link.written.IsNull() || (actor.IsNull() && !entityStandIns_.Contains(link.entity))) {
        return false;
    }

    const ObjectHandle held = FindActorAround(link.written);
    const ActorRecord* record = FindActorRecord(held);
    return held != actor && record != nullptr && record->state != ActorState::PendingDestroy;
}

Result<bool> World::KeepsEntityLink(const detail::EntityLink& link) noexcept {
    Array<uint32> counts(allocator_);
    FieldValue value(allocator_);
    Result<void> read = level_reference_rows::ReadCounts(objects_, Access(), link.referrer,
                                                         link.path.View(), counts);
    if (read && !world_entity_links::SameCounts(counts.View(), link.counts.View())) {
        return Result<bool>::Success(false);
    }

    if (read) {
        read = PathRead(objects_, Access(), link.referrer, PropertyPath{link.path.View()}, value);
    }

    if (!read) {
        // 할당 실패와 빌려진 객체(Busy)는 판정하지 못한 것이다. 그 밖은 가리키는 쪽이 끝났거나
        // 자리가 사라졌다.
        return read.Error() == ErrorCode::OutOfMemory || read.Error() == ErrorCode::Busy
                   ? Result<bool>::Failure(read.Error())
                   : Result<bool>::Success(false);
    }

    if (value.reference == link.written) {
        return Result<bool>::Success(true);
    }

    // Sparks 배열 원소의 사라진 대상은 null로 읽힌다(최상위 필드는 옛 handle 그대로다). 대상이 살아
    // 있는데 null이면 게임이 지운 것이다.
    return Result<bool>::Success(value.reference.IsNull() &&
                                 !objects_.AcquireType(Access(), link.written));
}

bool World::IsFilledByEntityLink(ObjectHandle object, const Guid& field) noexcept {
    for (uint32 at = entityLinks_.FirstOf(FindActorAround(object));
         at != detail::EntityLinkTable::None; at = entityLinks_.Links()[at].byActor.next) {
        const detail::EntityLink& link = entityLinks_.Links()[at];
        if (link.referrer != object || link.written.IsNull() || link.path[0].fieldId != field) {
            continue;
        }

        const auto kept = KeepsEntityLink(link);
        if (!kept || kept.Value()) {
            return true;
        }
    }

    return false;
}

Result<void> World::FillEntityLinksTo(ObjectHandle level,
                                      Array<ChangedEntityLink>& changed) noexcept {
    Array<ObjectHandle> actors(allocator_);
    auto listed = With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
        if (auto copied = actors.TryAppend(owner.Actors()); !copied) {
            return copied;
        }

        return actors.TryAppend(owner.SpawnedActors());
    });
    if (!listed) {
        return listed;
    }

    Result<void> outcome = Result<void>::Success();
    for (const ObjectHandle actor : actors) {
        const ActorRecord* record = FindActorRecord(actor);
        if (record == nullptr) {
            continue;
        }

        // 이 Level의 연결은 앞에서 채웠다.
        if (auto filled = FillEntityLinksToEntity(record->entityId, level, changed);
            !filled && outcome) {
            outcome = Move(filled);
        }
    }

    return outcome;
}

Result<void> World::FillEntityLinksToEntity(const Guid& entity, ObjectHandle skippedLevel,
                                            Array<ChangedEntityLink>& changed) noexcept {
    Result<void> outcome = Result<void>::Success();
    RetireStandIn(entity);
    for (uint32 at = entityLinks_.First(entity); at != detail::EntityLinkTable::None;) {
        detail::EntityLink& link = entityLinks_.Links()[at];
        const uint32 next = link.byEntity.next;
        if (link.level != skippedLevel) {
            auto filled =
                FillEntityLinkInto(link, TellsEntityLinkOf(link.actor) ? &changed : nullptr);
            if (!filled && outcome) {
                outcome = Move(filled);
            }
        }

        at = link.referrer.IsNull() ? entityLinks_.Remove(at, next) : next;
    }

    return outcome;
}

void World::ReleaseEntityLinks(ObjectHandle level) noexcept {
    for (detail::EntityLink& link : entityLinks_.Links()) {
        if (link.level == level) {
            link.referrer = ObjectHandle{};
        }
    }

    entityLinks_.Compact();
}

void World::JudgeEntityLinksTo(const Guid& entity) noexcept {
    for (uint32 at = entityLinks_.First(entity); at != detail::EntityLinkTable::None;) {
        const detail::EntityLink& link = entityLinks_.Links()[at];
        const uint32 next = link.byEntity.next;
        // 읽지 못하면(할당 실패·빌려진 객체) 연결을 둔다: 다음에 풀 때 다시 본다.
        const bool drop = !link.written.IsNull() && !link.referrer.IsNull() && [&]() noexcept {
            const auto kept = KeepsEntityLink(link);
            return kept && !kept.Value();
        }();
        at = drop ? entityLinks_.Remove(at, next) : next;
    }
}

uint32 World::RemapEntityLinks(ActorRegenerationRemap remap, void* user) noexcept {
    uint32 changed = 0;
    for (detail::EntityLink& link : entityLinks_.Links()) {
        for (ObjectHandle* handle : {&link.referrer, &link.written}) {
            const ObjectHandle fresh = handle->IsNull() ? *handle : remap(user, *handle);
            if (fresh != *handle) {
                *handle = fresh;
                ++changed;
            }
        }

        // 새 객체 없이 끝난 참조 주체다. 경로가 새 타입에 없으면 다음에 풀 때 버린다.
        const bool ended = !link.referrer.IsNull() && IsEndedForRegeneration(link.referrer);
        if (ended ||
            (!link.actor.IsNull() && FindActorRecord(remap(user, link.actor)) == nullptr)) {
            link.referrer = ObjectHandle{};
        }
    }

    entityLinks_.Compact();
    for (detail::EntityLink& link : entityLinks_.Links()) {
        link.actor = link.actor.IsNull() ? link.actor : remap(user, link.actor);
    }

    entityLinks_.ReindexActors();
    entityStandIns_.ForEach([&](const Guid&, EntityStandIn& standIn) noexcept {
        for (ObjectHandle* handle :
             {&standIn.actor, &standIn.hidden, &standIn.nextActor, &standIn.nextHidden}) {
            *handle = handle->IsNull() ? *handle : remap(user, *handle);
        }
    });
    EraseStandInsWithout(ObjectHandle{});
    return changed;
}

void World::WarnEntityLink(ObjectHandle referrer, Span<const PathStep> path, const Guid& entity,
                           ErrorCode error) noexcept {
    String text(allocator_);
    if (!FormatPropertyPath(objects_, Access(), PathTarget(referrer), PropertyPath{path}, text)) {
        text.Clear();
        (void)text.TryAppend(StringView("?"));
    }

    Log::Warning(LogWorld,
                 "Object slot {Referrer} cannot take its saved reference at {Path} to entity "
                 "{Entity}, which arrived later ({Error}); it stays null",
                 referrer.slot, text.View(), entity, ErrorCodeName(error));
}

} // namespace rocks
