#include "AssetBrowserModel.h"

#include "../AssetBrowserLog.h"
#include "../Views/AssetBrowserTexts.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Text/NameOrder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/MissingPluginText.h>
#include <Localization/TextSort.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor {

namespace {

// 마운트 뿌리 표시 이름이다(UE와 같다 — 22.5절 ST8a4 7).
constexpr StringView GameRootLabel = "Content";
constexpr StringView EngineRootLabel = "Engine";

// 에셋 키 공간을 폴더 키 공간과 나누는 값이다(같은 비교 키의 폴더·에셋 — 22.5절 ST8a4 4).
constexpr uint64 AssetViewKeySalt = 0x9E3779B97F4A7C15ull;

// 마지막 '/' 뒤 byte 자리다(없으면 0).
usize NameOffset(StringView path) noexcept {
    usize offset = 0;
    for (usize at = 0; at < path.ByteCount(); ++at) {
        if (path.Data()[at] == '/') {
            offset = at + 1;
        }
    }

    return offset;
}

// '/' 앞까지의 구성 요소 하나를 떼어 낸다(text가 비면 거짓).
bool NextComponent(StringView& text, StringView& component) noexcept {
    if (text.IsEmpty()) {
        return false;
    }

    usize end = 0;
    while (end < text.ByteCount() && text.Data()[end] != '/') {
        ++end;
    }

    component = text.SliceBytes(0, end);
    text = end < text.ByteCount() ? text.SliceBytes(end + 1, text.ByteCount() - end - 1)
                                  : StringView();
    return true;
}

// 비교 키 byte 순이다.
bool KeyLess(StringView left, StringView right) noexcept {
    return StringView::CompareBytes(left, right) < 0;
}

StringView ToView(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// 배치의 마운트를 보이는 뿌리 순서로 모은다: `/Game`, 플러그인(이름 순 — 끝의 숫자는 값),
// `/Engine`(UE Content Browser처럼 프로젝트 콘텐츠가 맨 위, 엔진이 맨 아래 — AssetSystem 4.8절 9).
// 오류: 할당 실패.
Result<void> ListBrowserMounts(const ProjectLayout& layout, Array<AssetMount>& out) noexcept {
    if (auto reserved = out.TryReserve(layout.MountCount()); !reserved) {
        return reserved;
    }

    const usize firstPlugin = AssetMountIndex(AssetMount::FirstPlugin);
    for (usize at = firstPlugin; at < layout.MountCount(); ++at) {
        (void)out.TryPushBack(AssetMountAt(at));
    }

    algo::Sort(out.View(), [&layout](AssetMount left, AssetMount right) noexcept {
        const StringView a = layout.MountKey(left);
        const StringView b = layout.MountKey(right);
        const int compared = CompareNamesByNumberSuffix(a, b);
        return compared != 0 ? compared < 0 : KeyLess(a, b);
    });
    if (layout.HasMount(AssetMount::Game)) {
        if (auto inserted = out.TryInsert(AssetMount::Game, 0); !inserted) {
            return inserted;
        }
    }

    return layout.HasMount(AssetMount::Engine) ? out.TryPushBack(AssetMount::Engine)
                                               : Result<void>::Success();
}

} // namespace

AssetBrowserModel::AssetBrowserModel(Allocator& allocator) noexcept
    : allocator_(allocator), folders_(allocator), roots_(allocator), folderIndex_(allocator),
      items_(allocator), viewKeyIndex_(allocator), itemIndex_(allocator), types_(allocator),
      typeIndex_(allocator) {
}

void AssetBrowserModel::Clear() noexcept {
    folderIndex_.Clear();
    viewKeyIndex_.Clear();
    itemIndex_.Clear();
    revision_ = AssetBrowserNoRevision;
    roots_.Clear();
    folders_.Clear();
    items_.Clear();
    for (const UniquePtr<AssetBrowserType>& type : types_) {
        type->count = 0;
    }
}

const AssetBrowserFolder* AssetBrowserModel::Folder(uint32 folder) const noexcept {
    return folder < folders_.Size() ? folders_[folder].Get() : nullptr;
}

uint32 AssetBrowserModel::FindFolderByPath(StringView path) const noexcept {
    // 마운트 뿌리("/Fishing")는 논리 경로가 아니다.
    for (const uint32 root : roots_) {
        if (EqualsIgnoringAsciiCase(folders_[root]->path.View(), path)) {
            return root;
        }
    }

    auto parsed = ParseLogicalPath(allocator_, path);
    return parsed ? FindFolderByKey(parsed.Value().Key()) : AssetBrowserNoFolder;
}

uint32 AssetBrowserModel::FindItemByKey(StringView key) const noexcept {
    const uint32* found = itemIndex_.Find(key);
    return found != nullptr ? *found : AssetBrowserNoItem;
}

uint64 AssetBrowserModel::FindViewKeyByPath(StringView path) const noexcept {
    const uint32 folder = FindFolderByPath(path);
    if (folder != AssetBrowserNoFolder) {
        return folders_[folder]->viewKey;
    }

    auto parsed = ParseLogicalPath(allocator_, path);
    const uint32 item = parsed ? FindItemByKey(parsed.Value().Key()) : AssetBrowserNoItem;
    return item != AssetBrowserNoItem ? items_[item]->viewKey : 0;
}

uint32 AssetBrowserModel::FindFolderByKey(StringView key) const noexcept {
    const uint32* found = folderIndex_.Find(key);
    return found != nullptr ? *found : AssetBrowserNoFolder;
}

uint32 AssetBrowserModel::FindFolderByViewKey(uint64 viewKey) const noexcept {
    const AssetBrowserViewEntry entry = FindEntryByViewKey(viewKey);
    return entry.folder ? entry.index : AssetBrowserNoFolder;
}

AssetBrowserViewEntry AssetBrowserModel::FindEntryByViewKey(uint64 viewKey) const noexcept {
    const AssetBrowserViewEntry* found = viewKeyIndex_.Find(viewKey);
    return found != nullptr ? *found : AssetBrowserViewEntry{};
}

bool AssetBrowserModel::IsBelow(uint32 folder, uint32 ancestor) const noexcept {
    if (ancestor == AssetBrowserNoFolder) {
        return folder < folders_.Size();
    }

    for (uint32 at = folder; at < folders_.Size(); at = folders_[at]->parent) {
        if (at == ancestor) {
            return true;
        }
    }

    return false;
}

Result<void> AssetBrowserModel::PathTo(uint32 folder, Array<uint32>& out) const noexcept {
    out.Clear();
    if (folder >= folders_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 at = folder; at < folders_.Size(); at = folders_[at]->parent) {
        if (auto pushed = out.TryPushBack(at); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    // 뿌리부터다.
    for (usize low = 0, high = out.Size() - 1; low < high; ++low, --high) {
        const uint32 swap = out[low];
        out[low] = out[high];
        out[high] = swap;
    }

    return Result<void>::Success();
}

uint64 AssetBrowserModel::UniqueViewKey(uint64 seed) const noexcept {
    uint64 key = seed;
    while (key == 0 || key == AssetBrowserAllViewKey || viewKeyIndex_.Contains(key)) {
        ++key;
    }

    return key;
}

Result<uint32> AssetBrowserModel::FindOrAddFolder(StringView path, StringView key, uint32 parent,
                                                  AssetMount mount) noexcept {
    if (const uint32* found = folderIndex_.Find(key)) {
        return Result<uint32>::Success(*found);
    }

    auto made = UniquePtr<AssetBrowserFolder>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<uint32>::Failure(made.Error());
    }

    AssetBrowserFolder& folder = *made.Value();
    Result<void> stored = folder.path.TryAssign(path);
    if (stored) {
        stored = folder.key.TryAssign(key);
    }

    if (!stored) {
        return Result<uint32>::Failure(stored.Error());
    }

    folder.nameOffset = NameOffset(folder.path.View());
    folder.parent = parent;
    folder.mount = mount;
    if (parent != AssetBrowserNoFolder) {
        folder.engineOwned = folders_[parent]->engineOwned;
        folder.plugin = folders_[parent]->plugin;
    } else if (mount == AssetMount::Engine) {
        folder.rootLabel = EngineRootLabel;
    } else if (mount == AssetMount::Game) {
        folder.rootLabel = GameRootLabel;
    }

    // 비교 키 해시가 이미 쓰였으면 다음 값이다(넣는 순서 기준 순번 — 22.5절).
    folder.viewKey = UniqueViewKey(HashStringBytes(key));
    const auto index = static_cast<uint32>(folders_.Size());
    if (auto pushed = folders_.TryPushBack(Move(made.Value())); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    // 항목 문자열이 키 view의 주인이다(옮겨도 UniquePtr 안 문자열 주소는 그대로다).
    if (auto indexed = folderIndex_.Insert(folders_[index]->key.View(), index); !indexed) {
        (void)folders_.TryPopBack();
        return Result<uint32>::Failure(indexed.Error());
    }

    if (auto indexed = viewKeyIndex_.Insert(folders_[index]->viewKey,
                                            AssetBrowserViewEntry{.folder = true, .index = index});
        !indexed) {
        (void)folderIndex_.Erase(folders_[index]->key.View());
        (void)folders_.TryPopBack();
        return Result<uint32>::Failure(indexed.Error());
    }

    Result<void> linked = parent == AssetBrowserNoFolder
                              ? roots_.TryPushBack(index)
                              : folders_[parent]->children.TryPushBack(index);
    if (!linked) {
        return Result<uint32>::Failure(linked.Error());
    }

    return Result<uint32>::Success(index);
}

Result<void> AssetBrowserModel::DescribeUnknownType(EditorAssetSession& session, ErrorCode error,
                                                    AssetBrowserType& type) noexcept {
    // 캐시가 id마다 한 번만 남긴다(22.5절 ST8a4 5).
    if (const Optional<PluginTypeOwner> owner = session.FindPluginType(type.id); owner.HasValue()) {
        Log::Warning(LogAssetBrowser,
                     "The asset type {Type} of the {Plugin} plugin is not available ({Reason}); it "
                     "is shown as Unknown",
                     owner->typeName, owner->pluginTitle, MissingPluginReason(owner->state));
        type.unknownReason = MissingPluginText(Text(AssetBrowserUnknownTypeSubjectText), *owner,
                                               session.ProjectFile());
    } else {
        Log::Warning(LogAssetBrowser,
                     "The asset type {Type} could not be resolved ({Error}); it is shown as "
                     "Unknown",
                     type.id, ErrorCodeName(error));
    }

    return type.name.TryAssign(UnknownAssetTypeName);
}

Result<uint32> AssetBrowserModel::FindOrAddType(EditorAssetSession& session, const TypeId& id,
                                                TypeRegistry* types,
                                                const AssetKindRegistry* kinds) noexcept {
    if (const uint32* found = typeIndex_.Find(id)) {
        return Result<uint32>::Success(*found);
    }

    auto made = UniquePtr<AssetBrowserType>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<uint32>::Failure(made.Error());
    }

    AssetBrowserType& type = *made.Value();
    type.id = id;
    Result<void> named = Result<void>::Success();
    auto lease =
        types != nullptr ? types->Acquire(id) : Result<TypeLease>::Failure(ErrorCode::NotReady);
    if (lease) {
        const auto& schema = lease.Value().Schema();
        const StringView name =
            schema.toolName.Size() != 0 ? ToView(schema.toolName) : ToView(schema.name);
        named = type.name.TryAssign(name);
    } else {
        named = DescribeUnknownType(session, lease.Error(), type);
    }

    if (!named) {
        return Result<uint32>::Failure(named.Error());
    }

    if (auto applied = ApplyKind(type, kinds); !applied) {
        return Result<uint32>::Failure(applied.Error());
    }

    const auto index = static_cast<uint32>(types_.Size());
    if (auto pushed = types_.TryPushBack(Move(made.Value())); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    if (auto indexed = typeIndex_.Insert(id, index); !indexed) {
        (void)types_.TryPopBack();
        return Result<uint32>::Failure(indexed.Error());
    }

    return Result<uint32>::Success(index);
}

uint32 AssetBrowserModel::FindTypeIndex(const TypeId& id) const noexcept {
    const uint32* found = typeIndex_.Find(id);
    return found != nullptr ? *found : AssetBrowserNoType;
}

Result<uint64> AssetBrowserModel::AddPendingItem(uint32 folder, StringView name,
                                                 uint32 type) noexcept {
    if (folder >= folders_.Size() || type >= types_.Size()) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    String path(allocator_);
    Result<void> built = path.TryAssign(folders_[folder]->path.View());
    if (built) {
        built = path.TryAppend("/");
    }

    if (built) {
        built = path.TryAppend(name);
    }

    if (!built) {
        return Result<uint64>::Failure(built.Error());
    }

    auto parsed = ParseLogicalPath(allocator_, path.View());
    if (!parsed) {
        return Result<uint64>::Failure(parsed.Error());
    }

    const StringView key = parsed.Value().Key();
    if (FindFolderByKey(key) != AssetBrowserNoFolder || FindItemByKey(key) != AssetBrowserNoItem) {
        return Result<uint64>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto added = AddItem(path.View(), key, folder, type, AssetId{}); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    return Result<uint64>::Success(items_[items_.Size() - 1]->viewKey);
}

Result<uint32> AssetBrowserModel::AddPendingFolder(uint32 parent, StringView name) noexcept {
    if (parent >= folders_.Size()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    // 이름은 경로 한 마디다(구분자가 들면 중간 폴더가 생긴다).
    for (const char unit : name) {
        if (unit == '/') {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }
    }

    String path(allocator_);
    Result<void> built = path.TryAssign(folders_[parent]->path.View());
    if (built) {
        built = path.TryAppend("/");
    }

    if (built) {
        built = path.TryAppend(name);
    }

    if (!built) {
        return Result<uint32>::Failure(built.Error());
    }

    auto parsed = ParseLogicalPath(allocator_, path.View());
    if (!parsed) {
        return Result<uint32>::Failure(parsed.Error());
    }

    const StringView key = parsed.Value().Key();
    if (FindFolderByKey(key) != AssetBrowserNoFolder || FindItemByKey(key) != AssetBrowserNoItem) {
        return Result<uint32>::Failure(ErrorCode::AlreadyExists);
    }

    auto added = FindOrAddFolder(path.View(), key, parent, folders_[parent]->mount);
    if (!added) {
        return added;
    }

    folders_[added.Value()]->pending = true;
    // 형제 사이 자리는 이름 순이다(트리·자산 보기가 다른 폴더와 같은 차례로 보인다).
    SortChildren();
    return added;
}

Result<void> AssetBrowserModel::AddItem(StringView path, StringView key, uint32 folder, uint32 type,
                                        AssetId id) noexcept {
    auto made = UniquePtr<AssetBrowserItem>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    AssetBrowserItem& item = *made.Value();
    Result<void> stored = item.path.TryAssign(path);
    if (stored) {
        stored = item.key.TryAssign(key);
    }

    if (!stored) {
        return stored;
    }

    item.nameOffset = NameOffset(item.path.View());
    item.folder = folder;
    item.type = type;
    item.id = id;
    item.pending = id.IsNull();
    item.viewKey = UniqueViewKey(HashStringBytes(key) ^ AssetViewKeySalt);
    const auto index = static_cast<uint32>(items_.Size());
    if (auto pushed = items_.TryPushBack(Move(made.Value())); !pushed) {
        return pushed;
    }

    if (auto indexed = viewKeyIndex_.Insert(items_[index]->viewKey,
                                            AssetBrowserViewEntry{.folder = false, .index = index});
        !indexed) {
        (void)items_.TryPopBack();
        return Result<void>::Failure(indexed.Error());
    }

    // 같은 비교 키 둘(색인 진단 대상)은 먼저 것만 찾힌다.
    if (itemIndex_.Find(items_[index]->key.View()) == nullptr) {
        if (auto keyed = itemIndex_.Insert(items_[index]->key.View(), index); !keyed) {
            (void)viewKeyIndex_.Erase(items_[index]->viewKey);
            (void)items_.TryPopBack();
            return Result<void>::Failure(keyed.Error());
        }
    }

    // 임시 항목은 색인에 없다 — 형식 칸 수(Filters 목록 조건)에 넣지 않는다.
    if (!id.IsNull()) {
        ++types_[type]->count;
    }

    return Result<void>::Success();
}

void AssetBrowserModel::SortChildren() noexcept {
    // 이름 순이고(끝의 숫자는 값 — UE SPathView 기본 정렬) 같은 값은 경로 비교 키 오름이다. 자식
    // 수가 작아 삽입 정렬로 충분하다.
    const auto precedes = [this](uint32 left, uint32 right) noexcept {
        const AssetBrowserFolder& a = *folders_[left];
        const AssetBrowserFolder& b = *folders_[right];
        const int compared = CompareNamesByNumberSuffix(a.Name(), b.Name());
        return compared != 0 ? compared < 0 : KeyLess(a.key.View(), b.key.View());
    };
    for (const UniquePtr<AssetBrowserFolder>& folder : folders_) {
        Array<uint32>& children = folder->children;
        for (usize at = 1; at < children.Size(); ++at) {
            const uint32 moving = children[at];
            usize hole = at;
            while (hole > 0 && precedes(moving, children[hole - 1])) {
                children[hole] = children[hole - 1];
                --hole;
            }

            children[hole] = moving;
        }
    }
}

Result<void> AssetBrowserModel::ApplyKind(AssetBrowserType& type,
                                          const AssetKindRegistry* kinds) noexcept {
    const AssetKindDesc* kind = kinds != nullptr ? kinds->Find(type.id) : nullptr;
    if (kind != nullptr) {
        type.displayName = kind->displayName.Clone();
        type.icon = kind->icon.IsNull() ? UnknownAssetTypeIcon : kind->icon;
        type.tint = kind->tint;
        type.categories =
            kind->categories != 0 ? kind->categories : AssetCategoryBit(AssetCategory::Misc);
        type.hasKind = true;
    } else {
        type.displayName = type.name.View() == UnknownAssetTypeName
                               ? Text(AssetBrowserUnknownTypeText)
                               : Text::FromValue(type.name.View());
        type.icon = UnknownAssetTypeIcon;
        type.tint = UnknownAssetTypeTint;
        type.categories = AssetCategoryBit(AssetCategory::Misc);
        type.hasKind = false;
    }

    bool changed = false;
    return ResolveLabel(type, changed);
}

Result<void> AssetBrowserModel::ResolveLabel(AssetBrowserType& type, bool& changed) noexcept {
    String shown(allocator_);
    if (resolver_.IsBound()) {
        if (auto resolved = resolver_.Execute(type.displayName, shown); !resolved) {
            return resolved;
        }
    } else if (auto assigned = shown.TryAssign(type.displayName.SourcePattern()); !assigned) {
        return assigned;
    }

    if (shown.View() == type.label.View()) {
        return Result<void>::Success();
    }

    changed = true;
    return type.label.TryAssign(shown.View());
}

Result<void> AssetBrowserModel::ResolveTypeLabels(bool& changed) noexcept {
    for (const UniquePtr<AssetBrowserType>& type : types_) {
        if (auto resolved = ResolveLabel(*type, changed); !resolved) {
            return resolved;
        }
    }

    return Result<void>::Success();
}

Result<void> AssetBrowserModel::SyncKinds(EditorAssetSession& session, TypeRegistry* types,
                                          const AssetKindRegistry* kinds) noexcept {
    const uint64 revision = kinds != nullptr ? kinds->Revision() : 0;
    if (kinds == syncedKinds_ && revision == kindsRevision_) {
        return Result<void>::Success();
    }

    for (const UniquePtr<AssetBrowserType>& type : types_) {
        if (auto applied = ApplyKind(*type, kinds); !applied) {
            return applied;
        }
    }

    // 등록된 종류마다 칸을 둔다(색인에 없는 형식도 Filters 메뉴에 보인다 — 33장 STD149). 형식
    // 등록부가 없으면 이름을 풀 수 없어 만들지 않는다.
    if (kinds != nullptr && types != nullptr) {
        for (usize at = 0; at < kinds->Count(); ++at) {
            if (kinds->At(at).isAbstract) {
                continue;
            }

            if (auto added = FindOrAddType(session, kinds->At(at).type, types, kinds); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    syncedKinds_ = kinds;
    kindsRevision_ = revision;
    return Result<void>::Success();
}

Result<void> AssetBrowserModel::Rebuild(EditorAssetSession& session, TypeRegistry* types,
                                        const AssetKindRegistry* kinds) noexcept {
    Clear();
    if (auto synced = SyncKinds(session, types, kinds); !synced) {
        return synced;
    }

    const uint64 revision = session.Revision();
    const ProjectLayout& layout = session.Layout();
    Array<AssetMount> mounts(allocator_);
    if (auto listed = ListBrowserMounts(layout, mounts); !listed) {
        Clear();
        return listed;
    }

    for (const AssetMount mount : mounts) {
        auto added = FindOrAddFolder(layout.MountName(mount), layout.MountKey(mount),
                                     AssetBrowserNoFolder, mount);
        if (!added) {
            Clear();
            return Result<void>::Failure(added.Error());
        }

        AssetBrowserFolder& root = *folders_[added.Value()];
        root.engineOwned = layout.IsEngineOwned(mount);
        root.plugin = AssetMountIndex(mount) >= AssetMountIndex(AssetMount::FirstPlugin);
    }

    // 색인 폴더다(빈 폴더 포함 — Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.12절 4). 비교 키
    // 순이라 부모가 자식보다 먼저 온다. 패키지 경로에서 나온 폴더와 같은 키는 하나다.
    Array<const AssetIndexFolder*> indexFolders(allocator_);
    for (const AssetMount mount : mounts) {
        indexFolders.Clear();
        if (auto listed = session.Service().Index().Folders(mount, indexFolders); !listed) {
            Clear();
            return listed;
        }

        for (const AssetIndexFolder* folder : indexFolders) {
            const StringView key = folder->key.View();
            usize slash = key.ByteCount();
            while (slash > 0 && key.Data()[slash - 1] != '/') {
                --slash;
            }

            const uint32 parent =
                slash > 0 ? FindFolderByKey(key.SliceBytes(0, slash - 1)) : AssetBrowserNoFolder;
            if (parent == AssetBrowserNoFolder) {
                Log::Error(LogAssetBrowser,
                           "Indexed folder '{Path}' has no parent folder in the Asset Browser; it "
                           "is not shown",
                           folder->path.View());
                continue;
            }

            if (auto added = FindOrAddFolder(folder->path.View(), key, parent, mount); !added) {
                Clear();
                return Result<void>::Failure(added.Error());
            }
        }
    }

    Array<const AssetIndexEntry*> entries(allocator_);
    if (auto listed = session.Service().Index().ListUnder(StringView(), true, entries); !listed) {
        Clear();
        return listed;
    }

    for (const AssetIndexEntry* entry : entries) {
        // 경로("/Game/A/B/Name")와 키("game/a/b/name")를 구성 요소마다 나란히 걷는다(대소문자
        // 접기가 byte 길이를 바꿀 수 있어 자리를 함께 쓰지 않는다). 마지막 구성 요소는 에셋
        // 이름이다.
        const StringView fullPath = entry->path.View();
        const StringView fullKey = entry->key.View();
        StringView pathRest = fullPath.SliceBytes(1, fullPath.ByteCount() - 1);
        StringView keyRest = fullKey;
        usize pathEnd = 1;
        usize keyEnd = 0;
        uint32 parent = AssetBrowserNoFolder;
        bool outside = false;
        StringView pathPart;
        StringView keyPart;
        while (NextComponent(pathRest, pathPart) && NextComponent(keyRest, keyPart)) {
            if (pathRest.IsEmpty() || keyRest.IsEmpty()) {
                break;
            }

            // 첫 구성 요소는 배치의 마운트 뿌리여야 한다(색인 계약 — 어기면 새 뿌리를 만들지 않고
            // 그 항목을 빼고 원인을 남긴다).
            if (parent == AssetBrowserNoFolder && folderIndex_.Find(keyPart) == nullptr) {
                outside = true;
                break;
            }

            pathEnd += (parent == AssetBrowserNoFolder ? 0 : 1) + pathPart.ByteCount();
            keyEnd += (parent == AssetBrowserNoFolder ? 0 : 1) + keyPart.ByteCount();
            auto folder = FindOrAddFolder(fullPath.SliceBytes(0, pathEnd),
                                          fullKey.SliceBytes(0, keyEnd), parent, entry->mount);
            if (!folder) {
                Clear();
                return Result<void>::Failure(folder.Error());
            }

            parent = folder.Value();
        }

        if (outside || parent == AssetBrowserNoFolder) {
            Log::Error(LogAssetBrowser,
                       "Indexed asset '{Path}' is not under a mount of the project layout; it "
                       "is not shown",
                       fullPath);
            continue;
        }

        auto type = FindOrAddType(session, entry->type, types, kinds);
        Result<void> added = type ? AddItem(fullPath, fullKey, parent, type.Value(), entry->id)
                                  : Result<void>::Failure(type.Error());
        if (!added) {
            Clear();
            return added;
        }
    }

    SortChildren();
    revision_ = revision;
    return Result<void>::Success();
}

bool AssetBrowserModel::IsShown(uint32 folder, bool showEngine, bool showPlugins) const noexcept {
    const AssetBrowserFolder& found = *folders_[folder];
    return (showEngine || !found.engineOwned) && (showPlugins || !found.plugin);
}

bool AssetBrowserModel::Precedes(uint64 left, uint64 right, const AssetBrowserQuery& query,
                                 Span<const uint32> typeRanks) const noexcept {
    const AssetBrowserViewEntry a = FindEntryByViewKey(left);
    const AssetBrowserViewEntry b = FindEntryByViewKey(right);
    if (a.folder != b.folder) {
        return a.folder;
    }

    const auto nameOf = [this](const AssetBrowserViewEntry& entry) noexcept {
        return entry.folder ? folders_[entry.index]->Name() : items_[entry.index]->Name();
    };
    const auto keyOf = [this](const AssetBrowserViewEntry& entry) noexcept {
        return entry.folder ? folders_[entry.index]->key.View() : items_[entry.index]->key.View();
    };
    int compared = 0;
    if (query.sort == AssetBrowserSortColumn::Type && !a.folder) {
        const uint32 left = typeRanks[items_[a.index]->type];
        const uint32 right = typeRanks[items_[b.index]->type];
        compared = left < right ? -1 : static_cast<int>(left > right);
    } else if (query.sort == AssetBrowserSortColumn::Path) {
        compared = CompareNamesByNumberSuffix(keyOf(a), keyOf(b));
    }

    if (compared == 0) {
        compared = CompareNamesByNumberSuffix(nameOf(a), nameOf(b));
    }

    if (compared != 0) {
        return query.ascending ? compared < 0 : compared > 0;
    }

    // 같은 값은 경로 비교 키 오름이다(방향과 무관 — 22.5절 ST8a4 4).
    return StringView::CompareBytes(keyOf(a), keyOf(b)) < 0;
}

Result<void> AssetBrowserModel::Collect(const AssetBrowserQuery& query,
                                        Array<uint64>& out) const noexcept {
    out.Clear();
    if (query.folder != AssetBrowserNoFolder && query.folder >= folders_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool filtering = query.flat || !query.search.IsEmpty() || query.types.Size() != 0 ||
                           query.typeCells.Size() != 0;
    const auto push = [&out](uint64 key) noexcept { return out.TryPushBack(key); };
    if (!filtering) {
        // 하위 폴더(All이면 보이는 뿌리)와 바로 아래 에셋이다.
        const Array<uint32>& children =
            query.folder == AssetBrowserNoFolder ? roots_ : folders_[query.folder]->children;
        for (const uint32 child : children) {
            if (IsShown(child, query.showEngine, query.showPlugins)) {
                if (auto pushed = push(folders_[child]->viewKey); !pushed) {
                    out.Clear();
                    return pushed;
                }
            }
        }

        if (query.folder != AssetBrowserNoFolder) {
            for (const UniquePtr<AssetBrowserItem>& item : items_) {
                if (item->folder == query.folder) {
                    if (auto pushed = push(item->viewKey); !pushed) {
                        out.Clear();
                        return pushed;
                    }
                }
            }
        }
    } else {
        for (const UniquePtr<AssetBrowserItem>& item : items_) {
            if (!IsShown(item->folder, query.showEngine, query.showPlugins) ||
                !IsBelow(item->folder, query.folder) ||
                !item->Name().Contains(query.search, StringComparison::IgnoreAsciiCase)) {
                continue;
            }

            bool typeShown = query.types.Size() == 0;
            for (const StringView name : query.types) {
                typeShown = typeShown || types_[item->type]->name.View() == name;
            }

            bool cellShown = query.typeCells.Size() == 0;
            for (const uint32 cell : query.typeCells) {
                cellShown = cellShown || item->type == cell;
            }

            typeShown = typeShown && cellShown;

            if (typeShown) {
                if (auto pushed = push(item->viewKey); !pushed) {
                    out.Clear();
                    return pushed;
                }
            }
        }
    }

    Array<uint32> typeRanks(allocator_);
    if (query.sort == AssetBrowserSortColumn::Type) {
        if (auto ranked = RankTypes(typeRanks); !ranked) {
            out.Clear();
            return ranked;
        }
    }

    out.Sort([this, &query, &typeRanks](uint64 left, uint64 right) noexcept {
        return Precedes(left, right, query, typeRanks.View());
    });
    return Result<void>::Success();
}

Result<void> AssetBrowserModel::RankTypes(Array<uint32>& out) const noexcept {
    Array<uint32> order(allocator_);
    for (usize index = 0; index < types_.Size(); ++index) {
        if (auto pushed = order.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    if (auto sorted = SortByShownText(order.View(), CurrentTextContext(),
                                      [this](uint32 type, ShownTextKey& key) noexcept {
                                          return key.Append(types_[type]->label.View());
                                      });
        !sorted) {
        return sorted;
    }

    if (auto sized = out.TryResize(types_.Size()); !sized) {
        return sized;
    }

    // 보이는 이름이 같은 형식은 같은 순위다(그 사이는 에셋 이름이 정한다).
    uint32 rank = 0;
    for (usize index = 0; index < order.Size(); ++index) {
        if (index != 0 &&
            types_[order[index]]->label.View() != types_[order[index - 1]]->label.View()) {
            ++rank;
        }

        out[order[index]] = rank;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
