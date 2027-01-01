#include "LevelReferenceRows.h"

#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Object/ObjectAccessContext.h>
#include <Object/PropertyPath.h>
#include <World/KeptLevelReferences.h>
#include <World/World.h>

#include <World/Component.generated.h>

// 대상을 찾지 못한 펼친 노드 참조 행의 보관이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절).
// 편집 World만 보관한다.
namespace rocks {

namespace kept_references {

// 보관한 행이 가리키는 자리의 지금 상태다.
enum class SlotState : uint8 {
    // 열 때와 같이 비어 있다.
    Empty,
    // 사용자가 값을 넣었거나 배열을 고쳤다. 보관한 행은 더 뜻이 없다.
    Changed
};

bool SamePath(const LevelExpandedReference& left, const LevelExpandedReference& right) noexcept {
    if (left.path.Size() != right.path.Size()) {
        return false;
    }

    for (usize index = 0; index < left.path.Size(); ++index) {
        const LevelExpandedReferenceStep& a = left.path[index];
        const LevelExpandedReferenceStep& b = right.path[index];
        if (a.field != b.field || a.indexed != b.indexed || (a.indexed && a.index != b.index)) {
            return false;
        }
    }

    return true;
}

Result<void> CopyRow(const LevelExpandedReference& from, LevelExpandedReference& to) noexcept {
    to.referrer = from.referrer;
    to.target.entity = from.target.entity;
    to.editorOnly = from.editorOnly;
    if (auto copied = to.target.subPath.TryAssign(from.target.subPath.View()); !copied) {
        return copied;
    }

    return to.path.TryAppend(from.path.View());
}

// 오류는 할당 실패뿐이다.
Result<SlotState> ReadSlot(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const detail::KeptLevelReference& entry, Allocator& allocator) noexcept {
    PathStep steps[MaxPropertyPathSteps];
    const Span<const PathStep> path = level_reference_rows::LoadPath(entry.row.path.View(), steps);
    const ObjectHandle referrer = entry.row.referrer.Handle();
    Array<uint32> counts(allocator);
    if (auto read = level_reference_rows::ReadCounts(registry, access, referrer, path, counts);
        !read) {
        return read.Error() == ErrorCode::OutOfMemory
                   ? Result<SlotState>::Failure(read.Error())
                   : Result<SlotState>::Success(SlotState::Changed);
    }

    for (usize index = 0; index < counts.Size(); ++index) {
        if (index >= entry.counts.Size() || counts[index] != entry.counts[index]) {
            return Result<SlotState>::Success(SlotState::Changed);
        }
    }

    FieldValue value(allocator);
    if (auto read = PathRead(registry, access, referrer, PropertyPath{path}, value); !read) {
        return read.Error() == ErrorCode::OutOfMemory
                   ? Result<SlotState>::Failure(read.Error())
                   : Result<SlotState>::Success(SlotState::Changed);
    }

    const bool empty = value.kind == ValueKind::WeakObjectReference && value.reference.IsNull();
    return Result<SlotState>::Success(empty ? SlotState::Empty : SlotState::Changed);
}

// 보관한 행을 끼울 자리다.
struct Insertion {
    // 저장 검증이 만든 행 가운데 이 번호 앞이다.
    uint32 at = 0;
    uint32 entry = 0;
};

} // namespace kept_references

Result<bool> World::NoteOrphanedReference(const LevelExpandedReference& row,
                                          Array<uint32>& counts) noexcept {
    PathStep steps[MaxPropertyPathSteps];
    const Span<const PathStep> path = level_reference_rows::LoadPath(row.path.View(), steps);
    const ObjectHandle referrer = row.referrer.Handle();
    counts.Clear();
    if (auto read = level_reference_rows::ReadCounts(objects_, Access(), referrer, path, counts);
        !read) {
        return read.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(read.Error())
                                                      : Result<bool>::Success(false);
    }

    // 비어 있는 자리만 보관한다. 경로가 지금 스키마에 없으면 저장이 낼 수 없다.
    return level_reference_rows::ReadsBackWeak(objects_, Access(), referrer, path, ObjectHandle{},
                                               allocator_);
}

bool World::IsReferrerSaved(ObjectHandle referrer, ObjectHandle level) noexcept {
    const ActorRecord* actor = FindActorRecord(FindActorAround(referrer));
    if (actor == nullptr || actor->level != level || actor->state == ActorState::PendingDestroy) {
        return false;
    }

    // 지운 Component와 그 안의 객체는 본문에 없다.
    ObjectHandle inside = referrer;
    while (!inside.IsNull() && inside != actor->handle) {
        if (const ComponentRecord* component = FindComponentRecord(inside); component != nullptr) {
            return !component->pendingDestroy;
        }

        // 지우기가 끝난 Component는 장부에 없고 객체만 수거될 때까지 남는다. 그동안 Outer는
        // 읽히지만 타입은 얻을 수 없다.
        const auto type = objects_.AcquireType(Access(), inside);
        if (!type || type.Value().IsA(ObjectTypeIdOf<Component>())) {
            return false;
        }

        const auto outer = objects_.GetOuter(Access(), inside);
        inside = outer ? outer.Value() : ObjectHandle{};
    }

    return !inside.IsNull();
}

Result<uint32> World::GetKeptReferenceCount(ObjectHandle level) const noexcept {
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<uint32>::Failure(ErrorCode::StaleHandle);
    }

    return Result<uint32>::Success(
        record->keptReferences.Get() != nullptr ? record->keptReferences->count : 0);
}

Result<uint32> World::MergeKeptReferences(ObjectHandle level,
                                          Array<LevelExpandedReference>& rows) noexcept {
    using namespace kept_references;
    const LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr) {
        return Result<uint32>::Failure(ErrorCode::StaleHandle);
    }

    if (record->keptReferences.Get() == nullptr) {
        return Result<uint32>::Success(0);
    }

    ObjectAccessScope scope(Access());
    const detail::KeptLevelReferences& held = *record->keptReferences;
    // 저장 검증은 객체마다 그 객체의 행을 이어서 낸다.
    HashMap<ObjectHandle, uint32> firstRow(allocator_);
    for (uint32 index = 0; index < rows.Size(); ++index) {
        const ObjectHandle referrer = rows[index].referrer.Handle();
        if (firstRow.Contains(referrer)) {
            continue;
        }

        if (auto added = firstRow.Insert(referrer, index); !added) {
            return Result<uint32>::Failure(added.Error());
        }
    }

    Array<Insertion> insertions(allocator_);
    uint32 cursor = 0;
    for (uint32 index = 0; index < held.entries.Size(); ++index) {
        const detail::KeptLevelReference& entry = held.entries[index];
        const ObjectHandle referrer = entry.row.referrer.Handle();
        if (!entry.kept) {
            // 이은 행은 대개 그대로 다음 순서에 있다.
            const auto matches = [&](uint32 at) noexcept {
                return at < rows.Size() && rows[at].referrer.Handle() == referrer &&
                       SamePath(rows[at], entry.row);
            };
            if (matches(cursor)) {
                ++cursor;
                continue;
            }

            const uint32* first = firstRow.Find(referrer);
            for (uint32 at = first != nullptr ? *first : static_cast<uint32>(rows.Size());
                 at < rows.Size() && rows[at].referrer.Handle() == referrer; ++at) {
                if (matches(at)) {
                    cursor = at + 1;
                    break;
                }
            }

            continue;
        }

        if (!IsReferrerSaved(referrer, level)) {
            continue;
        }

        auto slot = ReadSlot(objects_, Access(), entry, allocator_);
        if (!slot) {
            return Result<uint32>::Failure(slot.Error());
        }

        if (slot.Value() != SlotState::Empty) {
            continue;
        }

        if (auto noted = insertions.TryPushBack(Insertion{cursor, index}); !noted) {
            return Result<uint32>::Failure(noted.Error());
        }
    }

    if (rows.Size() + insertions.Size() > MaxLevelExpandedReferences) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    if (!insertions.IsEmpty()) {
        algo::Sort(insertions.View(), [](const Insertion& left, const Insertion& right) noexcept {
            return left.at != right.at ? left.at < right.at : left.entry < right.entry;
        });
        Allocator& storage = rows.GetAllocator();
        Array<LevelExpandedReference> merged(storage);
        if (auto reserved = merged.TryReserve(rows.Size() + insertions.Size()); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }

        // 복사가 실패해도 rows가 그대로이게 보관한 행부터 만든다.
        Array<LevelExpandedReference> copies(storage);
        if (auto reserved = copies.TryReserve(insertions.Size()); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }

        for (const Insertion& insertion : insertions) {
            LevelExpandedReference copy(storage);
            if (auto copied = CopyRow(held.entries[insertion.entry].row, copy); !copied) {
                return Result<uint32>::Failure(copied.Error());
            }

            (void)copies.TryPushBack(Move(copy));
        }

        usize next = 0;
        for (uint32 index = 0; index <= rows.Size(); ++index) {
            for (; next < insertions.Size() && insertions[next].at == index; ++next) {
                (void)merged.TryPushBack(Move(copies[next]));
            }

            if (index < rows.Size()) {
                (void)merged.TryPushBack(Move(rows[index]));
            }
        }

        rows = Move(merged);
    }

    return Result<uint32>::Success(static_cast<uint32>(insertions.Size()));
}

void World::DropReplacedReferences(ObjectHandle level) noexcept {
    using namespace kept_references;
    LevelRecord* record = FindLevelRecord(level);
    if (record == nullptr || record->keptReferences.Get() == nullptr) {
        return;
    }

    ObjectAccessScope scope(Access());
    detail::KeptLevelReferences& held = *record->keptReferences;
    for (detail::KeptLevelReference& entry : held.entries) {
        // 지우기를 되돌리면 다시 본문에 들 수 있으므로 지운 객체의 보관은 남긴다.
        if (!entry.kept || !IsReferrerSaved(entry.row.referrer.Handle(), level)) {
            continue;
        }

        // 읽지 못하면(할당 실패) 다음 저장이 다시 본다.
        auto slot = ReadSlot(objects_, Access(), entry, allocator_);
        if (slot && slot.Value() == SlotState::Changed) {
            entry.kept = false;
            --held.count;
        }
    }

    if (held.count == 0) {
        record->keptReferences.Reset();
    }
}

Result<uint32> World::RestoreKeptReferences(ObjectHandle level) noexcept {
    if (auto checked = CheckPlacementLevel(level); !checked) {
        return Result<uint32>::Failure(checked.Error());
    }

    LevelRecord* record = FindLevelRecord(level);
    if (record->keptReferences.Get() == nullptr) {
        return Result<uint32>::Success(0);
    }

    ObjectAccessScope scope(Access());
    detail::KeptLevelReferences& held = *record->keptReferences;
    for (detail::KeptLevelReference& entry : held.entries) {
        if (!entry.kept || !IsReferrerSaved(entry.row.referrer.Handle(), level)) {
            continue;
        }

        const ObjectHandle actor = FindLevelEntity(entry.row.target.entity, level);
        const ObjectHandle target = actor.IsNull()
                                        ? ObjectHandle{}
                                        : DescendEntityPath(actor, entry.row.target.subPath.View());
        if (target.IsNull()) {
            continue;
        }

        auto slot = kept_references::ReadSlot(objects_, Access(), entry, allocator_);
        if (!slot) {
            return Result<uint32>::Failure(slot.Error());
        }

        if (slot.Value() != kept_references::SlotState::Empty) {
            continue;
        }

        PathStep steps[MaxPropertyPathSteps];
        const Span<const PathStep> path =
            level_reference_rows::LoadPath(entry.row.path.View(), steps);
        if (auto restored = PathRestoreWeakReference(
                objects_, Access(), entry.row.referrer.Handle(), PropertyPath{path}, target);
            !restored) {
            // 같은 이름의 다른 타입이 돌아온 경우 등이다. 행은 그대로 지킨다.
            if (restored.Error() == ErrorCode::OutOfMemory) {
                return Result<uint32>::Failure(restored.Error());
            }

            continue;
        }

        entry.kept = false;
        --held.count;
    }

    const uint32 remaining = held.count;
    if (remaining == 0) {
        record->keptReferences.Reset();
    }

    return Result<uint32>::Success(remaining);
}

void World::RemapKeptReferences(ActorRegenerationRemap remap, void* user) noexcept {
    for (LevelRecord& record : levels_) {
        if (record.keptReferences.Get() == nullptr) {
            continue;
        }

        for (detail::KeptLevelReference& entry : record.keptReferences->entries) {
            const ObjectHandle referrer = entry.row.referrer.Handle();
            if (!referrer.IsNull()) {
                entry.row.referrer = WeakObjectRef<Object>(remap(user, referrer));
            }
        }
    }
}

} // namespace rocks
