#include "AssetBrowserModel.h"

#include "../AssetBrowserLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>

namespace rocks::editor {

namespace {

// 배치에서 보이는 마운트 순서다(UE Content Browser처럼 프로젝트 콘텐츠가 위).
constexpr AssetMount BrowserMountOrder[] = {AssetMount::Game, AssetMount::Engine};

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
    const usize count = left.ByteCount() < right.ByteCount() ? left.ByteCount() : right.ByteCount();
    for (usize at = 0; at < count; ++at) {
        const auto a = static_cast<uint8>(left.Data()[at]);
        const auto b = static_cast<uint8>(right.Data()[at]);
        if (a != b) {
            return a < b;
        }
    }

    return left.ByteCount() < right.ByteCount();
}

} // namespace

AssetBrowserModel::AssetBrowserModel(Allocator& allocator) noexcept
    : allocator_(allocator), folders_(allocator), roots_(allocator), folderIndex_(allocator),
      viewKeyIndex_(allocator), items_(allocator) {
}

void AssetBrowserModel::Clear() noexcept {
    folderIndex_.Clear();
    viewKeyIndex_.Clear();
    roots_.Clear();
    folders_.Clear();
    items_.Clear();
    selected_ = AssetBrowserNoFolder;
}

const AssetBrowserFolder* AssetBrowserModel::Folder(uint32 folder) const noexcept {
    return folder < folders_.Size() ? folders_[folder].Get() : nullptr;
}

uint32 AssetBrowserModel::FindFolderByPath(StringView path) const noexcept {
    AssetMount mount = AssetMount::Game;
    auto isMount = TryParseAssetMount(allocator_, path, mount);
    StringView key;
    Result<LogicalPath> parsed = Result<LogicalPath>::Failure(ErrorCode::NotFound);
    if (isMount && isMount.Value()) {
        key = AssetMountKey(mount);
    } else {
        parsed = ParseLogicalPath(allocator_, path);
        if (!parsed) {
            return AssetBrowserNoFolder;
        }

        key = parsed.Value().Key();
    }

    const uint32* found = folderIndex_.Find(key);
    return found != nullptr ? *found : AssetBrowserNoFolder;
}

uint32 AssetBrowserModel::FindFolderByViewKey(uint64 viewKey) const noexcept {
    const uint32* found = viewKeyIndex_.Find(viewKey);
    return found != nullptr ? *found : AssetBrowserNoFolder;
}

Result<uint32> AssetBrowserModel::FindOrAddFolder(StringView path, StringView key,
                                                  uint32 parent) noexcept {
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
    // 비교 키 해시가 이미 다른 폴더 것이면 다음 값을 쓴다(순번 — 0은 목록 부품이 쓰지 않는다).
    folder.viewKey = HashStringBytes(key);
    while (folder.viewKey == 0 || viewKeyIndex_.Contains(folder.viewKey)) {
        ++folder.viewKey;
    }

    const auto index = static_cast<uint32>(folders_.Size());
    if (auto pushed = folders_.TryPushBack(Move(made.Value())); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    // 항목 문자열이 키 view의 주인이다(옮겨도 UniquePtr 안 문자열 주소는 그대로다).
    if (auto indexed = folderIndex_.Insert(folders_[index]->key.View(), index); !indexed) {
        (void)folders_.TryPopBack();
        return Result<uint32>::Failure(indexed.Error());
    }

    if (auto indexed = viewKeyIndex_.Insert(folders_[index]->viewKey, index); !indexed) {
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

void AssetBrowserModel::SortChildren() noexcept {
    // 자식 수가 작아 삽입 정렬로 충분하다(키 byte 순 — 색인 순서와 같다).
    for (const UniquePtr<AssetBrowserFolder>& folder : folders_) {
        Array<uint32>& children = folder->children;
        for (usize at = 1; at < children.Size(); ++at) {
            const uint32 moving = children[at];
            usize hole = at;
            while (hole > 0 && KeyLess(folders_[moving]->key.View(),
                                       folders_[children[hole - 1]]->key.View())) {
                children[hole] = children[hole - 1];
                --hole;
            }

            children[hole] = moving;
        }
    }
}

Result<void> AssetBrowserModel::Rebuild(EditorAssetSession& session) noexcept {
    // 고른 폴더는 비교 키로 다시 찾는다(사라졌으면 남은 부모).
    String selectedKey(allocator_);
    if (const AssetBrowserFolder* selected = Folder(selected_)) {
        if (auto kept = selectedKey.TryAssign(selected->key.View()); !kept) {
            Clear();
            return kept;
        }
    }

    Clear();
    const ProjectLayout& layout = session.Layout();
    for (const AssetMount mount : BrowserMountOrder) {
        if (!layout.HasMount(mount)) {
            continue;
        }

        if (auto added =
                FindOrAddFolder(AssetMountName(mount), AssetMountKey(mount), AssetBrowserNoFolder);
            !added) {
            Clear();
            return Result<void>::Failure(added.Error());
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
        StringView pathPart;
        StringView keyPart;
        while (NextComponent(pathRest, pathPart) && NextComponent(keyRest, keyPart)) {
            if (pathRest.IsEmpty() || keyRest.IsEmpty()) {
                break;
            }

            // 첫 구성 요소는 배치의 마운트 뿌리여야 한다(색인 계약 — 어기면 새 뿌리를 만들지 않고
            // 그 항목을 빼고 원인을 남긴다).
            if (parent == AssetBrowserNoFolder && folderIndex_.Find(keyPart) == nullptr) {
                Log::Error(LogAssetBrowser,
                           "Indexed asset '{Path}' is not under a mount of the project layout; it "
                           "is not shown",
                           fullPath);
                break;
            }

            pathEnd += (parent == AssetBrowserNoFolder ? 0 : 1) + pathPart.ByteCount();
            keyEnd += (parent == AssetBrowserNoFolder ? 0 : 1) + keyPart.ByteCount();
            auto folder = FindOrAddFolder(fullPath.SliceBytes(0, pathEnd),
                                          fullKey.SliceBytes(0, keyEnd), parent);
            if (!folder) {
                Clear();
                return Result<void>::Failure(folder.Error());
            }

            parent = folder.Value();
        }
    }

    SortChildren();
    uint32 select = roots_.IsEmpty() ? AssetBrowserNoFolder : roots_[0];
    StringView wanted = selectedKey.View();
    while (!wanted.IsEmpty()) {
        if (const uint32* found = folderIndex_.Find(wanted)) {
            select = *found;
            break;
        }

        // 남은 가장 가까운 부모로 올라간다.
        const usize name = NameOffset(wanted);
        wanted = name == 0 ? StringView() : wanted.SliceBytes(0, name - 1);
    }

    if (select == AssetBrowserNoFolder) {
        return Result<void>::Success();
    }

    return SelectFolder(session, select);
}

Result<void> AssetBrowserModel::SelectFolder(EditorAssetSession& session, uint32 folder) noexcept {
    if (folder >= folders_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    selected_ = folder;
    return CollectItems(session);
}

Result<void> AssetBrowserModel::CollectItems(EditorAssetSession& session) noexcept {
    items_.Clear();
    Array<const AssetIndexEntry*> entries(allocator_);
    if (auto listed =
            session.Service().Index().ListUnder(folders_[selected_]->path.View(), false, entries);
        !listed) {
        return listed;
    }

    for (const AssetIndexEntry* entry : entries) {
        auto made = UniquePtr<AssetBrowserItem>::TryMake(allocator_, allocator_);
        Result<void> stored = made ? made.Value()->path.TryAssign(entry->path.View())
                                   : Result<void>::Failure(made.Error());
        if (stored) {
            made.Value()->nameOffset = NameOffset(made.Value()->path.View());
            stored = items_.TryPushBack(Move(made.Value()));
        }

        if (!stored) {
            items_.Clear();
            return stored;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
