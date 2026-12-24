#include "OutlinerModel.h"

#include "../LevelEditorLog.h"
#include "OutlinerActions.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

StringView OutlinerSchemaText(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// Actor 항목 키의 씨앗이다(entityGuid 두 칸을 섞는다 — guid가 비면 handle 해시).
uint64 KeySeed(const Actor& actor, ObjectHandle handle) noexcept {
    const Guid guid = actor.GetEntityGuid();
    if (guid == Guid{}) {
        return Hash<ObjectHandle>{}(handle);
    }

    return HashCombine(MixHash(guid.high), MixHash(guid.low));
}

} // namespace

OutlinerModel::OutlinerModel(Allocator& allocator) noexcept
    : allocator_(allocator), items_(allocator), roots_(allocator), keyIndex_(allocator),
      actorIndex_(allocator), query_(allocator), worldLabel_(allocator) {
}

void OutlinerModel::Clear() noexcept {
    items_.Clear();
    roots_.Clear();
    keyIndex_.Clear();
    actorIndex_.Clear();
    worldLabel_.Clear();
    hasWorld_ = false;
}

bool OutlinerModel::HasWorldItem() const noexcept {
    return hasWorld_;
}

StringView OutlinerModel::WorldLabel() const noexcept {
    return worldLabel_.View();
}

uint64 OutlinerModel::UniqueKey(uint64 seed) const noexcept {
    uint64 key = seed;
    while (key == 0 || key == OutlinerWorldItemKey || keyIndex_.Contains(key)) {
        ++key;
    }

    return key;
}

Result<void> OutlinerModel::AddActor(World& world, ObjectHandle actor) noexcept {
    auto borrowed = world.Resolve<Actor>(actor);
    if (!borrowed) {
        return Result<void>::Success();
    }

    auto resolved = borrowed.Value().Get();
    if (!resolved) {
        return Result<void>::Success();
    }

    const Actor& object = *resolved.Value();
    OutlinerItem item(allocator_);
    item.key = UniqueKey(KeySeed(object, actor));
    item.actor = actor;
    auto order = world.GetSpawnOrder(actor);
    item.order = order ? order.Value() : 0;
    if (auto lease = world.Objects().AcquireType(world.Access(), actor)) {
        const auto& schema = lease.Value().Schema();
        item.typeId = schema.id;
        if (auto named = item.type.TryAssign(schema.toolName.Size() != 0
                                                 ? OutlinerSchemaText(schema.toolName)
                                                 : OutlinerSchemaText(schema.name));
            !named) {
            return named;
        }
    } else {
        // 형 이름 칸이 비고, label도 비면 행 이름이 빈다 — 원인을 남긴다.
        Log::Warning(LogLevelEditor,
                     "The Outliner could not read the type of an actor ({Error}); its type is "
                     "not shown",
                     ErrorCodeName(lease.Error()));
    }

    const StringView label = object.Label();
    item.labelEmpty = label.IsEmpty();
    if (auto named = item.label.TryAssign(item.labelEmpty ? item.type.View() : label); !named) {
        return named;
    }

    const auto index = static_cast<uint32>(items_.Size());
    if (auto indexed = keyIndex_.Insert(item.key, index); !indexed) {
        return Result<void>::Failure(indexed.Error());
    }

    if (auto indexed = actorIndex_.Insert(actor, index); !indexed) {
        return Result<void>::Failure(indexed.Error());
    }

    return items_.TryPushBack(Move(item));
}

Result<void> OutlinerModel::Rebuild(World& world, ObjectHandle level,
                                    StringView levelName) noexcept {
    Clear();
    Result<void> failure = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (!failure || world.IsPendingDestroy(actor)) {
            return;
        }

        auto borrowed = world.Resolve<Actor>(actor);
        if (!borrowed) {
            return;
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved || resolved.Value()->GetLevel() != level ||
            OutlinerActions::IsHiddenActor(world, actor)) {
            return;
        }

        failure = AddActor(world, actor);
    });
    if (!failure) {
        Clear();
        return failure;
    }

    // 부모는 같은 레벨 항목일 때만 잇는다(다른 레벨 부모면 뿌리 — 24.5절 세부 1).
    for (OutlinerItem& item : items_) {
        item.parent = FindByActor(OutlinerActions::ParentActor(world, item.actor));
    }

    // Actor가 정한 부모가 다시 그 Actor에 붙어 있으면 부착 부모로 돌아간다(24.5절 세부 13).
    // 부착만으로는 고리가 생기지 않는다.
    for (uint32 index = 0; index < items_.Size(); ++index) {
        const uint32 attached = FindByActor(AttachParentActor(world, items_[index].actor));
        if (items_[index].parent != attached && IsInCycle(index)) {
            items_[index].parent = attached;
        }
    }

    if (auto applied = ApplyView(); !applied) {
        Clear();
        return applied;
    }

    // 레벨이 없으면 World 줄도 없다(41장 41.4절 1).
    if (level.IsNull()) {
        return Result<void>::Success();
    }

    if (auto named = worldLabel_.TryAssign(levelName); !named) {
        Clear();
        return named;
    }

    hasWorld_ = true;
    return Result<void>::Success();
}

bool OutlinerModel::IsInCycle(uint32 item) const noexcept {
    uint32 current = items_[item].parent;
    for (usize steps = 0; current != OutlinerNoItem && steps < items_.Size(); ++steps) {
        if (current == item) {
            return true;
        }

        current = items_[current].parent;
    }

    return false;
}

uint32 OutlinerModel::ItemCount() const noexcept {
    return static_cast<uint32>(items_.Size());
}

const OutlinerItem& OutlinerModel::Item(uint32 index) const noexcept {
    return items_[index];
}

uint32 OutlinerModel::FindByKey(uint64 key) const noexcept {
    const uint32* found = keyIndex_.Find(key);
    return found ? *found : OutlinerNoItem;
}

uint32 OutlinerModel::FindByActor(ObjectHandle actor) const noexcept {
    const uint32* found = actorIndex_.Find(actor);
    return found ? *found : OutlinerNoItem;
}

uint32 OutlinerModel::RootCount() const noexcept {
    return static_cast<uint32>(roots_.Size());
}

uint32 OutlinerModel::RootAt(uint32 index) const noexcept {
    return index < roots_.Size() ? roots_[index] : OutlinerNoItem;
}

uint32 OutlinerModel::ChildCount(uint32 parent) const noexcept {
    return parent < items_.Size() ? static_cast<uint32>(items_[parent].children.Size()) : 0;
}

uint32 OutlinerModel::ChildAt(uint32 parent, uint32 index) const noexcept {
    if (parent >= items_.Size() || index >= items_[parent].children.Size()) {
        return OutlinerNoItem;
    }

    return items_[parent].children[index];
}

bool OutlinerModel::Precedes(uint32 a, uint32 b) const noexcept {
    const OutlinerItem& left = items_[a];
    const OutlinerItem& right = items_[b];
    int compared = 0;
    if (sortColumn_ == OutlinerSortColumn::Type) {
        compared = CompareIgnoringAsciiCase(left.type.View(), right.type.View());
    }

    if (compared == 0) {
        compared = CompareIgnoringAsciiCase(left.label.View(), right.label.View());
    }

    if (compared != 0) {
        return ascending_ ? compared < 0 : compared > 0;
    }

    // 같은 값은 Spawn 순번 오름이다(방향과 무관 — 다시 만들어도 순서가 흔들리지 않는다).
    return left.order != right.order ? left.order < right.order : a < b;
}

Result<void> OutlinerModel::ApplyView() noexcept {
    const StringView query = query_.View();
    for (OutlinerItem& item : items_) {
        item.included =
            query.IsEmpty() || item.label.View().Contains(query, StringComparison::IgnoreAsciiCase);
        item.children.Clear();
    }

    if (!query.IsEmpty()) {
        // 맞는 항목의 조상도 든다(부착 규칙이 고리를 막지만 깊이는 항목 수로 묶는다).
        for (usize i = 0; i < items_.Size(); ++i) {
            if (!items_[i].included) {
                continue;
            }

            uint32 current = items_[i].parent;
            for (usize steps = 0; current != OutlinerNoItem && steps < items_.Size(); ++steps) {
                items_[current].included = true;
                current = items_[current].parent;
            }
        }
    }

    roots_.Clear();
    for (usize i = 0; i < items_.Size(); ++i) {
        const OutlinerItem& item = items_[i];
        if (!item.included) {
            continue;
        }

        Array<uint32>& siblings =
            item.parent == OutlinerNoItem ? roots_ : items_[item.parent].children;
        if (auto pushed = siblings.TryPushBack(static_cast<uint32>(i)); !pushed) {
            return pushed;
        }
    }

    const auto precedes = [this](uint32 a, uint32 b) noexcept { return Precedes(a, b); };
    roots_.Sort(precedes);
    for (OutlinerItem& item : items_) {
        item.children.Sort(precedes);
    }

    return Result<void>::Success();
}

Result<void> OutlinerModel::SetFilter(StringView query) noexcept {
    if (auto assigned = query_.TryAssign(query); !assigned) {
        return assigned;
    }

    return ApplyView();
}

bool OutlinerModel::IsFiltering() const noexcept {
    return !query_.IsEmpty();
}

StringView OutlinerModel::Filter() const noexcept {
    return query_.View();
}

Result<void> OutlinerModel::SetSort(OutlinerSortColumn column, bool ascending) noexcept {
    sortColumn_ = column;
    ascending_ = ascending;
    return ApplyView();
}

OutlinerSortColumn OutlinerModel::SortColumn() const noexcept {
    return sortColumn_;
}

bool OutlinerModel::IsAscending() const noexcept {
    return ascending_;
}

OutlinerActorCounts OutlinerModel::CountActors() const noexcept {
    OutlinerActorCounts counts;
    for (const OutlinerItem& item : items_) {
        ++counts.total;
        counts.shown += item.included ? 1u : 0u;
    }

    return counts;
}

} // namespace rocks::editor
