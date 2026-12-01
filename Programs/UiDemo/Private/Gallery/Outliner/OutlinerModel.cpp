#include "OutlinerModel.h"

#include <Core/Text/StringBuilder.h>

namespace rocks::ui::gallery {

namespace {

// UE 이름 검사 문구다(SceneOutlinerHelpers.cpp 238·259·277행).
constexpr StringView BlankNameError = "Names cannot be left blank";
constexpr StringView FolderSlashError = "Folder names cannot contain / or \\.";
constexpr StringView FolderExistsError = "A folder with this name already exists at this level";
// UE FActorFolders::GetDefaultFolderName 무늬("NewFolder{0}", 1부터)다.
constexpr StringView NewFolderStem = "NewFolder";
constexpr uint32 FirstNewFolderSuffix = 1;
constexpr StringView WorldLabel = "Untitled";

char LowerAscii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// 대소문자를 무시한 비교다(ASCII — 견본 이름은 영어다). a가 앞이면 음수다.
int32 CompareNoCase(StringView a, StringView b) noexcept {
    const usize count = a.ByteCount() < b.ByteCount() ? a.ByteCount() : b.ByteCount();
    for (usize i = 0; i < count; ++i) {
        const char x = LowerAscii(a.Data()[i]);
        const char y = LowerAscii(b.Data()[i]);
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }

    if (a.ByteCount() == b.ByteCount()) {
        return 0;
    }

    return a.ByteCount() < b.ByteCount() ? -1 : 1;
}

bool ContainsNoCase(StringView text, StringView part) noexcept {
    if (part.ByteCount() > text.ByteCount()) {
        return false;
    }

    for (usize start = 0; start + part.ByteCount() <= text.ByteCount(); ++start) {
        usize i = 0;
        while (i < part.ByteCount() &&
               LowerAscii(text.Data()[start + i]) == LowerAscii(part.Data()[i])) {
            ++i;
        }

        if (i == part.ByteCount()) {
            return true;
        }
    }

    return false;
}

StringView Trim(StringView text) noexcept {
    usize begin = 0;
    usize end = text.ByteCount();
    while (begin < end && (text.Data()[begin] == ' ' || text.Data()[begin] == '\t')) {
        ++begin;
    }

    while (end > begin && (text.Data()[end - 1] == ' ' || text.Data()[end - 1] == '\t')) {
        --end;
    }

    return StringView(text.Data() + begin, end - begin);
}

} // namespace

OutlinerModel::OutlinerModel(Allocator& allocator) noexcept
    : allocator_(allocator), items_(allocator), query_(allocator) {
}

Result<void> OutlinerModel::Seed() noexcept {
    if (!items_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    namespace classes = outliner_classes;
    auto world = Add(OutlinerNoItem, OutlinerItemKind::World, classes::World, WorldLabel);
    if (!world) {
        return Result<void>::Failure(world.Error());
    }

    struct Seeded {
        StringView folder;
        const OutlinerActorClass& type;
        StringView label;
    };

    // 26.11절 견본 장면이다(폴더 이름이 비면 World 바로 아래).
    const Seeded actors[] = {
        {"Lighting", classes::DirectionalLight, "DirectionalLight"},
        {"Lighting", classes::SkyLight, "SkyLight"},
        {"Lighting", classes::HeightFog, "HeightFog"},
        {"Lighting", classes::PointLight, "PointLight"},
        {"Gameplay", classes::PlayerStart, "PlayerStart"},
        {"Gameplay", classes::DecalActor, "DecalActor"},
        {"Geometry", classes::StaticMeshActor, "Floor"},
        {"Geometry", classes::StaticMeshActor, "Cube"},
        {"Geometry", classes::StaticMeshActor, "Sphere"},
        {"Geometry", classes::StaticMeshActor, "Lighthouse"},
        {{}, classes::StaticMeshActor, "SM_Rock"},
    };
    constexpr StringView folders[] = {"Lighting", "Gameplay", "Geometry", "Empty"};
    uint32 folderIds[sizeof(folders) / sizeof(folders[0])] = {};
    for (usize i = 0; i < sizeof(folders) / sizeof(folders[0]); ++i) {
        auto added = Add(world.Value(), OutlinerItemKind::Folder, classes::Folder, folders[i]);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        folderIds[i] = added.Value();
    }

    for (const Seeded& actor : actors) {
        uint32 parent = world.Value();
        for (usize i = 0; i < sizeof(folders) / sizeof(folders[0]); ++i) {
            if (folders[i] == actor.folder) {
                parent = folderIds[i];
            }
        }

        auto added = Add(parent, OutlinerItemKind::Actor, actor.type, actor.label);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<uint32> OutlinerModel::Add(uint32 parent, OutlinerItemKind kind,
                                  const OutlinerActorClass& type, StringView label) noexcept {
    OutlinerItem item(allocator_);
    if (!item.label.TryAssign(label)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    item.id = nextId_;
    item.parent = parent;
    item.order = nextOrder_;
    item.kind = kind;
    item.type = &type;
    if (auto pushed = items_.TryPushBack(Move(item)); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    ++nextId_;
    ++nextOrder_;
    return Result<uint32>::Success(nextId_ - 1);
}

Span<const OutlinerItem> OutlinerModel::Items() const noexcept {
    return items_.View();
}

uint32 OutlinerModel::WorldId() const noexcept {
    return items_.IsEmpty() ? OutlinerNoItem : items_[0].id;
}

usize OutlinerModel::IndexOf(uint32 id) const noexcept {
    for (usize i = 0; i < items_.Size(); ++i) {
        if (items_[i].id == id) {
            return i;
        }
    }

    return items_.Size();
}

const OutlinerItem* OutlinerModel::Find(uint32 id) const noexcept {
    const usize index = IndexOf(id);
    return index < items_.Size() ? &items_[index] : nullptr;
}

OutlinerItem* OutlinerModel::FindMutable(uint32 id) noexcept {
    const usize index = IndexOf(id);
    return index < items_.Size() ? &items_[index] : nullptr;
}

uint32 OutlinerModel::ParentOf(uint32 id) const noexcept {
    const OutlinerItem* item = Find(id);
    return item ? item->parent : OutlinerNoItem;
}

bool OutlinerModel::IsBelow(uint32 id, uint32 ancestor) const noexcept {
    // 깊이는 항목 수를 넘지 않는다(부모 고리가 생기지 않게 만든다).
    uint32 current = ParentOf(id);
    for (usize steps = 0; current != OutlinerNoItem && steps < items_.Size(); ++steps) {
        if (current == ancestor) {
            return true;
        }

        current = ParentOf(current);
    }

    return false;
}

bool OutlinerModel::Precedes(const OutlinerItem& a, const OutlinerItem& b) const noexcept {
    // 폴더가 먼저다(UE 폴더 항목 우선 정렬).
    const bool folderA = a.kind == OutlinerItemKind::Folder;
    const bool folderB = b.kind == OutlinerItemKind::Folder;
    if (folderA != folderB) {
        return folderA;
    }

    if (!sorted_) {
        return a.order < b.order;
    }

    int32 compared = sortColumn_ == OutlinerSortColumn::Type
                         ? CompareNoCase(a.type->name, b.type->name)
                         : CompareNoCase(a.label.View(), b.label.View());
    if (compared == 0 && sortColumn_ == OutlinerSortColumn::Type) {
        compared = CompareNoCase(a.label.View(), b.label.View());
    }

    if (compared == 0) {
        return a.order < b.order;
    }

    return ascending_ ? compared < 0 : compared > 0;
}

uint32 OutlinerModel::ChildCount(uint32 parent) const noexcept {
    uint32 count = 0;
    for (const OutlinerItem& item : items_) {
        if (item.parent == parent && item.included) {
            ++count;
        }
    }

    return count;
}

uint32 OutlinerModel::ChildAt(uint32 parent, uint32 index) const noexcept {
    // 정렬 순서로 index번째다 — 자기보다 앞서는 형제 수가 index인 항목(견본 항목은 수십 개다).
    for (const OutlinerItem& item : items_) {
        if (item.parent != parent || !item.included) {
            continue;
        }

        uint32 before = 0;
        for (const OutlinerItem& other : items_) {
            if (&other != &item && other.parent == parent && other.included &&
                Precedes(other, item)) {
                ++before;
            }
        }

        if (before == index) {
            return item.id;
        }
    }

    return OutlinerNoItem;
}

bool OutlinerModel::HasActorsBelow(uint32 id) const noexcept {
    for (const OutlinerItem& item : items_) {
        if (item.kind == OutlinerItemKind::Actor && IsBelow(item.id, id)) {
            return true;
        }
    }

    return false;
}

bool OutlinerModel::IsHidden(uint32 id) const noexcept {
    const OutlinerItem* self = Find(id);
    if (!self) {
        return false;
    }

    if (self->kind == OutlinerItemKind::Actor) {
        return self->hidden;
    }

    bool any = false;
    for (const OutlinerItem& item : items_) {
        if (item.kind == OutlinerItemKind::Actor && IsBelow(item.id, id)) {
            if (!item.hidden) {
                return false;
            }

            any = true;
        }
    }

    return any;
}

void OutlinerModel::SetHidden(uint32 id, bool hidden) noexcept {
    for (OutlinerItem& item : items_) {
        if (item.kind == OutlinerItemKind::Actor && (item.id == id || IsBelow(item.id, id))) {
            item.hidden = hidden;
        }
    }
}

StringView OutlinerModel::ValidateName(uint32 id, StringView name) const noexcept {
    const OutlinerItem* self = Find(id);
    const StringView trimmed = Trim(name);
    if (trimmed.IsEmpty()) {
        return BlankNameError;
    }

    if (!self || self->kind != OutlinerItemKind::Folder || self->label.View() == trimmed) {
        return {};
    }

    for (usize i = 0; i < trimmed.ByteCount(); ++i) {
        if (trimmed.Data()[i] == '/' || trimmed.Data()[i] == '\\') {
            return FolderSlashError;
        }
    }

    for (const OutlinerItem& item : items_) {
        if (item.id != id && item.parent == self->parent && item.kind == OutlinerItemKind::Folder &&
            item.label.View() == trimmed) {
            return FolderExistsError;
        }
    }

    return {};
}

Result<void> OutlinerModel::Rename(uint32 id, StringView name) noexcept {
    OutlinerItem* item = FindMutable(id);
    if (!item || !ValidateName(id, name).IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!item->label.TryAssign(Trim(name))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ApplyFilter();
    return Result<void>::Success();
}

Result<uint32> OutlinerModel::AddFolder(uint32 parent) noexcept {
    const OutlinerItem* owner = Find(parent);
    if (!owner || owner->kind == OutlinerItemKind::Actor) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    StringBuilder<> name(allocator_);
    for (uint32 suffix = FirstNewFolderSuffix; suffix != 0; ++suffix) {
        name.Clear();
        if (!name.TryAppendFormat("{}{}", NewFolderStem, suffix)) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        bool taken = false;
        for (const OutlinerItem& item : items_) {
            taken = taken || (item.parent == parent && item.kind == OutlinerItemKind::Folder &&
                              item.label.View() == name.View());
        }

        if (!taken) {
            auto added =
                Add(parent, OutlinerItemKind::Folder, outliner_classes::Folder, name.View());
            ApplyFilter();
            return added;
        }
    }

    return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
}

Result<void> OutlinerModel::Remove(uint32 id) noexcept {
    const usize index = IndexOf(id);
    if (index >= items_.Size() || items_[index].kind == OutlinerItemKind::World) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 폴더를 지우면 아래 항목은 그 폴더의 부모로 올라간다(UE 폴더 삭제).
    const uint32 parent = items_[index].parent;
    for (OutlinerItem& item : items_) {
        if (item.parent == id) {
            item.parent = parent;
        }
    }

    if (auto removed = items_.TryRemoveAt(index); !removed) {
        return removed;
    }

    ApplyFilter();
    return Result<void>::Success();
}

Result<void> OutlinerModel::SetFilter(StringView query) noexcept {
    if (!query_.TryAssign(query)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ApplyFilter();
    return Result<void>::Success();
}

void OutlinerModel::ApplyFilter() noexcept {
    const StringView query = query_.View();
    for (OutlinerItem& item : items_) {
        item.included = query.IsEmpty() || ContainsNoCase(item.label.View(), query);
    }

    if (query.IsEmpty()) {
        return;
    }

    // 맞는 항목의 조상도 든다.
    for (const OutlinerItem& item : items_) {
        if (!item.included) {
            continue;
        }

        uint32 current = item.parent;
        for (usize steps = 0; current != OutlinerNoItem && steps < items_.Size(); ++steps) {
            OutlinerItem* ancestor = FindMutable(current);
            if (!ancestor) {
                break;
            }

            ancestor->included = true;
            current = ancestor->parent;
        }
    }
}

bool OutlinerModel::IsFiltering() const noexcept {
    return !query_.IsEmpty();
}

void OutlinerModel::SetSort(bool enabled, OutlinerSortColumn column, bool ascending) noexcept {
    sorted_ = enabled;
    sortColumn_ = column;
    ascending_ = ascending;
}

bool OutlinerModel::IsSorted() const noexcept {
    return sorted_;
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
        if (item.kind == OutlinerItemKind::Actor) {
            ++counts.total;
            counts.shown += item.included ? 1u : 0u;
        }
    }

    return counts;
}

} // namespace rocks::ui::gallery
