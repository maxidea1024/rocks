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

Result<void> World::AdoptEntityLinks(ObjectHandle level) noexcept {
    // 배치의 hook이 그 레벨을 지웠을 수 있다.
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr || record->pendingDestroy) {
        return Result<void>::Success();
    }

    ObjectAccessScope scope(Access());
    LogContextScope context("World", Name());
    const Guid instance = record->instanceGuid;
    Array<LevelEntityLink> rows(allocator_);
    auto taken =
        With<Level>(level, [&](Level& owner) noexcept { rows = Move(owner.entityLinks_); });
    if (!taken) {
        return taken;
    }

    const usize first = entityLinks_.Links().Size();
    for (const LevelEntityLink& row : rows) {
        if (auto added = AddEntityLink(level, instance, row); !added) {
            return added;
        }
    }

    // 새 연결은 가리키는 쪽이 이 Level이라 아직 시작 전이다: 통지 없이 채운다(로드 fixup).
    for (usize index = first; index < entityLinks_.Links().Size(); ++index) {
        if (auto filled = FillEntityLink(entityLinks_.Links()[index]); !filled) {
            return Result<void>::Failure(filled.Error());
        }
    }

    Array<ChangedEntityLink> changed(allocator_);
    if (first != 0) {
        if (auto filled = FillEntityLinksTo(level, first, changed); !filled) {
            return filled;
        }
    }

    entityLinks_.Compact();
    // 통지는 표를 다 고친 뒤에 낸다(구독자가 World를 바꿀 수 있다).
    for (const ChangedEntityLink& link : changed) {
        (void)objects_.NotifyIfTarget(Access(), link.referrer, link.field);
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

Result<bool> World::FillEntityLink(detail::EntityLink& link) noexcept {
    const ObjectHandle actor = FindActorByEntityId(link.entity);
    if (link.referrer.IsNull() || actor.IsNull()) {
        return Result<bool>::Success(false);
    }

    const ObjectHandle target = DescendEntityPath(actor, link.subPath.View());
    if (target.IsNull()) {
        return Result<bool>::Success(false);
    }

    auto kept = KeepsEntityLink(link);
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
    if (auto restored = PathRestoreWeakReference(objects_, Access(), link.referrer, path, target);
        !restored) {
        if (restored.Error() == ErrorCode::OutOfMemory) {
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

Result<void> World::FillEntityLinksTo(ObjectHandle level, usize end,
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

    for (const ObjectHandle actor : actors) {
        const ActorRecord* record = FindActorRecord(actor);
        if (record == nullptr) {
            continue;
        }

        for (uint32 at = entityLinks_.First(record->entityId);
             at != detail::EntityLinkTable::None;) {
            detail::EntityLink& link = entityLinks_.Links()[at];
            const bool earlier = at < end;
            at = link.next;
            if (!earlier) {
                continue; // 이번에 넣은 연결은 이미 채웠다
            }

            const ChangedEntityLink row{link.referrer, link.path[0].fieldId};
            auto filled = FillEntityLink(link);
            if (!filled) {
                return Result<void>::Failure(filled.Error());
            }

            if (filled.Value()) {
                if (auto pushed = changed.TryPushBack(row); !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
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
