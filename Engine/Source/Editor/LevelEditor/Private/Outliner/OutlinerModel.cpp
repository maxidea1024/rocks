#include "OutlinerModel.h"

#include "../LevelEditorLog.h"
#include "OutlinerActions.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Text/NameOrder.h>
#include <EditorBackend/WorldEditing/ActorFolders.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <Localization/TextContext.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

StringView OutlinerSchemaText(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

uint64 GuidKeySeed(const Guid& guid) noexcept {
    return HashCombine(MixHash(guid.high), MixHash(guid.low));
}

// Actor 항목 키의 씨앗이다(entityGuid 두 칸을 섞는다 — guid가 비면 handle 해시).
uint64 KeySeed(const Actor& actor, ObjectHandle handle) noexcept {
    const Guid guid = actor.GetEntityGuid();
    return guid == Guid{} ? Hash<ObjectHandle>{}(handle) : GuidKeySeed(guid);
}

// 형제 사이의 종류 차례다(정렬 방향과 무관하다): 레벨 스크립트, 폴더(UE FFolderTreeItem 정렬
// 우선순위), Actor.
uint32 KindRank(OutlinerItemKind kind) noexcept {
    switch (kind) {
    case OutlinerItemKind::LevelScript:
        return 0;
    case OutlinerItemKind::Folder:
        return 1;
    case OutlinerItemKind::Actor:
        return 2;
    }

    return 2;
}

} // namespace

OutlinerModel::OutlinerModel(Allocator& allocator) noexcept
    : allocator_(allocator), folders_(allocator), items_(allocator), roots_(allocator),
      keyIndex_(allocator), actorIndex_(allocator), folderIndex_(allocator), query_(allocator),
      worldLabel_(allocator), keptFolders_(allocator) {
}

void OutlinerModel::Clear() noexcept {
    folders_.Clear();
    items_.Clear();
    roots_.Clear();
    keyIndex_.Clear();
    actorIndex_.Clear();
    folderIndex_.Clear();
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

Result<void> OutlinerModel::AddFolder(const LevelFolder& folder) noexcept {
    OutlinerItem item(allocator_);
    item.kind = OutlinerItemKind::Folder;
    item.key = UniqueKey(GuidKeySeed(folder.id));
    item.folder = folder.id;
    item.empty = true;
    item.order = items_.Size();
    if (auto named = item.label.TryAssign(folder.label.View()); !named) {
        return named;
    }

    const auto index = static_cast<uint32>(items_.Size());
    if (auto indexed = keyIndex_.Insert(item.key, index); !indexed) {
        return Result<void>::Failure(indexed.Error());
    }

    if (auto indexed = folderIndex_.Insert(folder.id, index); !indexed) {
        return Result<void>::Failure(indexed.Error());
    }

    return items_.TryPushBack(Move(item));
}

Result<void> OutlinerModel::AddActor(World& world, ObjectHandle actor, OutlinerItemKind kind,
                                     const World* editWorld) noexcept {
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
    item.kind = kind;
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

    if (kind == OutlinerItemKind::LevelScript) {
        auto label = ResolveText(Text(OutlinerLevelScriptLabelText), CurrentTextContext());
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        if (auto named = item.label.TryAssign(label.Value().value.View()); !named) {
            return named;
        }
    } else {
        const StringView label = object.Label();
        item.hidden = object.IsTemporarilyHiddenInEditor();
        item.folder = ActorFolders::FolderOf(world, actor);
        item.labelEmpty = label.IsEmpty();
        if (editWorld != nullptr) {
            const Guid entity = object.GetEntityGuid();
            item.gameOnly = entity == Guid{} || editWorld->FindActorByEntityId(entity).IsNull();
        }

        if (auto named = item.label.TryAssign(item.labelEmpty ? item.type.View() : label); !named) {
            return named;
        }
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

Result<void> OutlinerModel::Rebuild(World& world, ObjectHandle level, StringView levelName,
                                    const World* editWorld) noexcept {
    Clear();
    // 레벨이 없으면 폴더도 없다. 폴더가 먼저라 Actor 키가 폴더 키를 비킨다.
    Result<void> failure = level.IsNull() ? Result<void>::Success() : folders_.Read(world, level);
    for (const LevelFolder& folder : folders_.Folders()) {
        if (failure) {
            failure = AddFolder(folder);
        }
    }

    // 레벨 없이 부르면 보일 Actor도 없다.
    const bool allLevels = !level.IsNull() && OutlinerActions::ShowsAllLevels(world);
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (!failure || world.IsPendingDestroy(actor)) {
            return;
        }

        auto borrowed = world.Resolve<Actor>(actor);
        if (!borrowed) {
            return;
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved || (!allLevels && resolved.Value()->GetLevel() != level) ||
            OutlinerActions::IsHiddenActor(world, actor)) {
            return;
        }

        failure = AddActor(world, actor, OutlinerItemKind::Actor, editWorld);
    });
    if (const ObjectHandle script = world.GetLevelScript(level); failure && !script.IsNull()) {
        failure = AddActor(world, script, OutlinerItemKind::LevelScript, editWorld);
    }

    if (!failure) {
        Clear();
        return failure;
    }

    LinkParents(world);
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

void OutlinerModel::LinkParents(World& world) noexcept {
    // 레벨 스크립트에 붙은 Actor는 부모가 없는 것으로 보인다(그 줄은 자식을 갖지 않는다).
    const auto findParent = [this](ObjectHandle actor) noexcept {
        const uint32 parent = FindByActor(actor);
        return IsLevelScript(parent) ? OutlinerNoItem : parent;
    };

    for (OutlinerItem& item : items_) {
        if (item.kind == OutlinerItemKind::Folder) {
            item.parent = FindByFolder(folders_.Find(item.folder)->parent);
            continue;
        }

        // 레벨 스크립트는 늘 뿌리다(Component를 더해 붙였어도).
        if (item.kind == OutlinerItemKind::LevelScript) {
            continue;
        }

        // 부모는 같은 레벨 항목일 때만 잇는다(다른 레벨 부모면 뿌리 — 24.5절 세부 1).
        item.parent = findParent(OutlinerActions::ParentActor(world, item.actor));
    }

    // Actor가 정한 부모가 다시 그 Actor에 붙어 있으면 부착 부모로 돌아간다(24.5절 세부 13).
    // 부착만으로는 고리가 생기지 않는다.
    for (uint32 index = 0; index < items_.Size(); ++index) {
        if (items_[index].kind != OutlinerItemKind::Actor) {
            continue;
        }

        const uint32 attached = findParent(AttachParentActor(world, items_[index].actor));
        if (items_[index].parent != attached && IsInCycle(index)) {
            items_[index].parent = attached;
        }
    }

    // 부모 Actor가 없으면 자기 폴더다(부모가 먼저 — STD291, 없는 폴더면 뿌리).
    for (OutlinerItem& item : items_) {
        if (item.kind == OutlinerItemKind::Actor && item.parent == OutlinerNoItem) {
            item.parent = FindByFolder(item.folder);
        }
    }

    // Actor가 든 폴더의 조상은 비지 않았다. 이미 그렇게 본 폴더면 그 위도 그렇다.
    for (const OutlinerItem& item : items_) {
        if (item.kind != OutlinerItemKind::Actor) {
            continue;
        }

        for (uint32 at = item.parent; IsFolder(at) && items_[at].empty; at = items_[at].parent) {
            items_[at].empty = false;
        }
    }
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

uint32 OutlinerModel::FindByFolder(const Guid& folder) const noexcept {
    const uint32* found = folderIndex_.Find(folder);
    return found ? *found : OutlinerNoItem;
}

bool OutlinerModel::IsActor(uint32 index) const noexcept {
    return index < items_.Size() && items_[index].kind == OutlinerItemKind::Actor;
}

bool OutlinerModel::IsFolder(uint32 index) const noexcept {
    return index < items_.Size() && items_[index].kind == OutlinerItemKind::Folder;
}

bool OutlinerModel::IsLevelScript(uint32 index) const noexcept {
    return index < items_.Size() && items_[index].kind == OutlinerItemKind::LevelScript;
}

uint32 OutlinerModel::FindLevelScript() const noexcept {
    for (uint32 index = 0; index < items_.Size(); ++index) {
        if (IsLevelScript(index)) {
            return index;
        }
    }

    return OutlinerNoItem;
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
    if (left.kind != right.kind) {
        return KindRank(left.kind) < KindRank(right.kind);
    }

    // 보임이 다르면 방향이 정하고, 같으면 방향과 무관하게 이름 오름이다.
    if (sortColumn_ == OutlinerSortColumn::Visibility && left.hidden != right.hidden) {
        return ascending_ ? left.hidden : !left.hidden;
    }

    int compared = 0;
    if (sortColumn_ == OutlinerSortColumn::Type) {
        compared = CompareIgnoringAsciiCase(left.type.View(), right.type.View());
    }

    if (compared == 0) {
        compared = CompareNamesNaturally(left.label.View(), right.label.View());
    }

    if (compared != 0) {
        const bool ascending = ascending_ || sortColumn_ == OutlinerSortColumn::Visibility;
        return ascending ? compared < 0 : compared > 0;
    }

    // 같은 값은 Spawn 순번 오름이다(방향과 무관 — 다시 만들어도 순서가 흔들리지 않는다).
    return left.order != right.order ? left.order < right.order : a < b;
}

Result<void> OutlinerModel::ApplyView() noexcept {
    const StringView query = query_.View();
    for (OutlinerItem& item : items_) {
        const bool hiddenEmpty =
            hideEmptyFolders_ && item.empty && !keptFolders_.Contains(item.folder);
        item.included =
            !hiddenEmpty && (query.IsEmpty() ||
                             item.label.View().Contains(query, StringComparison::IgnoreAsciiCase));
        item.children.Clear();
    }

    if (!query.IsEmpty() || hideEmptyFolders_) {
        // 맞는 항목과 남긴 빈 폴더의 조상도 든다(부착 규칙이 고리를 막지만 깊이는 항목 수로
        // 묶는다).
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

    // 보임 정렬이 폴더의 값을 쓰므로 정렬보다 먼저다.
    UpdateFolderVisibility();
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

Result<void> OutlinerModel::SetHideEmptyFolders(bool hide) noexcept {
    hideEmptyFolders_ = hide;
    keptFolders_.Clear();
    return ApplyView();
}

Result<void> OutlinerModel::KeepFolders(Span<const Guid> folders) noexcept {
    keptFolders_.Clear();
    for (const Guid& folder : folders) {
        if (auto kept = keptFolders_.Add(folder); !kept) {
            return Result<void>::Failure(kept.Error());
        }
    }

    return Result<void>::Success();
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
        if (item.kind != OutlinerItemKind::Actor) {
            continue;
        }

        ++counts.total;
        counts.shown += item.included ? 1u : 0u;
    }

    return counts;
}

bool OutlinerModel::RefreshVisibility(const World& world) noexcept {
    bool changed = false;
    for (OutlinerItem& item : items_) {
        if (item.kind != OutlinerItemKind::Actor) {
            continue;
        }

        const bool hidden = world.IsActorTemporarilyHiddenInEditor(item.actor);
        changed = changed || hidden != item.hidden;
        item.hidden = hidden;
    }

    if (changed) {
        UpdateFolderVisibility();
    }

    return changed;
}

void OutlinerModel::UpdateFolderVisibility() noexcept {
    for (OutlinerItem& item : items_) {
        if (item.kind == OutlinerItemKind::Folder) {
            item.hidden = false;
            item.containsActors = false;
        }
    }

    // 폴더에 바로 든 Actor마다 조상 폴더를 채운다. 이미 같은 결론이면 멈춘다(조상도 그렇다).
    for (const OutlinerItem& item : items_) {
        if (item.kind != OutlinerItemKind::Actor || !item.included) {
            continue;
        }

        for (uint32 at = item.parent; IsFolder(at); at = items_[at].parent) {
            OutlinerItem& folder = items_[at];
            if (folder.containsActors && (item.hidden || !folder.hidden)) {
                break;
            }

            folder.hidden = item.hidden;
            folder.containsActors = true;
        }
    }
}

bool OutlinerModel::IsWorldVisible() const noexcept {
    bool counted = false;
    for (const uint32 root : roots_) {
        const OutlinerItem& item = items_[root];
        if (item.kind == OutlinerItemKind::LevelScript ||
            (item.kind == OutlinerItemKind::Folder && !item.containsActors)) {
            continue;
        }

        if (!item.hidden) {
            return true;
        }

        counted = true;
    }

    return !counted;
}

Result<void> OutlinerModel::AppendSubtree(uint32 item, Array<ObjectHandle>& out) const noexcept {
    if (item >= items_.Size()) {
        return Result<void>::Success();
    }

    // 깊은 부착에도 호출 깊이가 늘지 않게 번호 목록으로 넓이 우선으로 훑는다.
    Array<uint32> pending(allocator_);
    if (auto pushed = pending.TryPushBack(item); !pushed) {
        return pushed;
    }

    for (usize i = 0; i < pending.Size(); ++i) {
        const OutlinerItem& current = items_[pending[i]];
        if (current.kind == OutlinerItemKind::Actor) {
            if (auto pushed = out.TryPushBack(current.actor); !pushed) {
                return pushed;
            }
        }

        if (auto appended = pending.TryAppend(current.children.View()); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> OutlinerModel::AppendFolderActors(uint32 folder, bool descendants,
                                               Array<ObjectHandle>& out) const noexcept {
    if (!IsFolder(folder)) {
        return Result<void>::Success();
    }

    for (const OutlinerItem& item : items_) {
        if (item.kind != OutlinerItemKind::Actor) {
            continue;
        }

        uint32 at = item.parent;
        while (descendants && at != OutlinerNoItem && at != folder) {
            at = items_[at].parent;
        }

        if (at != folder) {
            continue;
        }

        if (auto pushed = out.TryPushBack(item.actor); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
