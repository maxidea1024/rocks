#include "LevelReferenceRows.h"

#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 셀 사이 참조 연결이다(Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.2절 e1-D5–D8): 편입한 Level의
// 행을 표로 옮기고, 대상이 상주할 때마다 weak 자리를 채우며, 게임이 바꾼 자리는 놓는다.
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
            note(FillEntityLinkInto(entityLinks_.Links()[index], resumed ? &changed : nullptr));
        }
    }

    if (first != 0) {
        note(FillEntityLinksTo(level, changed));
    }

    record = FindLevelRecord(level);
    if (!outcome && record != nullptr &&
        (outcome.Error() == ErrorCode::OutOfMemory || outcome.Error() == ErrorCode::Busy)) {
        record->entityLinksUnfinished = true;
        entityLinksUnfinished_ = true;
    }

    entityLinks_.Compact();
    // 통지는 표를 다 고친 뒤에 낸다(구독자가 World를 바꿀 수 있다). 다 채우지 못했어도 채운 것은
    // 알린다.
    for (const ChangedEntityLink& link : changed) {
        // 표시가 구독자보다 먼저다. 구독자 안에서 다시 채워 이것을 덮어도 앞의 것은 이미 물어 갔다.
        entityLinkNotice_ = link;
        (void)objects_.NotifyIfTarget(Access(), link.referrer, link.field);
        entityLinkNotice_ = ChangedEntityLink{};
    }

    return outcome;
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
    if (entityLinks_.Links().IsEmpty()) {
        return;
    }

    ObjectAccessScope scope(Access());
    bool dropped = false;
    for (detail::EntityLink& link : entityLinks_.Links()) {
        ObjectHandle inside = link.referrer;
        while (!inside.IsNull() && GetOwningActor(inside).IsNull()) {
            const auto outer = objects_.GetOuter(Access(), inside);
            inside = outer ? outer.Value() : ObjectHandle{};
        }

        if (!inside.IsNull() && GetOwningActor(inside) == actor &&
            !keeps(owner, *this, link.referrer, link.path.View(), link.entity)) {
            link.referrer = ObjectHandle{};
            dropped = true;
        }
    }

    if (dropped) {
        entityLinks_.Compact();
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
    const ObjectHandle actor = FindActorByEntityId(link.entity);
    if (link.referrer.IsNull() || actor.IsNull()) {
        return Result<bool>::Success(false);
    }

    const ObjectHandle target = DescendEntityPath(actor, link.subPath.View());
    if (target.IsNull()) {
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
    for (const detail::EntityLink& link : entityLinks_.Links()) {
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

        for (uint32 at = entityLinks_.First(record->entityId);
             at != detail::EntityLinkTable::None;) {
            detail::EntityLink& link = entityLinks_.Links()[at];
            at = link.next;
            // 이 Level의 연결은 앞에서 채웠다.
            if (link.level == level) {
                continue;
            }

            if (auto filled = FillEntityLinkInto(link, &changed); !filled && outcome) {
                outcome = Move(filled);
            }
        }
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
    bool dropped = false;
    for (uint32 at = entityLinks_.First(entity); at != detail::EntityLinkTable::None;) {
        detail::EntityLink& link = entityLinks_.Links()[at];
        at = link.next;
        if (link.written.IsNull() || link.referrer.IsNull()) {
            continue;
        }

        // 읽지 못하면(할당 실패·빌려진 객체) 연결을 둔다: 다음에 풀 때 다시 본다.
        if (auto kept = KeepsEntityLink(link); kept && !kept.Value()) {
            link.referrer = ObjectHandle{};
            dropped = true;
        }
    }

    if (dropped) {
        entityLinks_.Compact();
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
        if (!link.referrer.IsNull() && IsEndedForRegeneration(link.referrer)) {
            link.referrer = ObjectHandle{};
        }
    }

    entityLinks_.Compact();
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
                 "Object slot {Referrer} cannot keep its reference at {Path} to entity {Entity} in "
                 "another streaming cell ({Error}); it stays null",
                 referrer.slot, text.View(), entity, ErrorCodeName(error));
}

} // namespace rocks
