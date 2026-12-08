#pragma once

#include "AssetBrowserFolder.h"
#include "AssetBrowserItem.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks::editor {

class EditorAssetSession;

// Asset Browser 화면 모델이다(Docs/Design/RocksStrata 22.5절 — ST8a3 뼈대: 폴더 트리와 고른 폴더
// 바로 아래 에셋, 읽기만). 세션 색인에서 만들고 revision이 바뀌면 다시 만든다. 고른 폴더는 비교
// 키로 다시 찾고, 사라졌으면 가장 가까운 남은 부모 폴더다. UI 스레드 전용이다.
class AssetBrowserModel {
public:
    explicit AssetBrowserModel(Allocator& allocator) noexcept;
    AssetBrowserModel(const AssetBrowserModel&) = delete;
    AssetBrowserModel& operator=(const AssetBrowserModel&) = delete;

    // 세션 색인에서 폴더 표와 고른 폴더 목록을 다시 만든다. 폴더는 배치의 마운트 뿌리와 에셋이 있는
    // 논리 디렉터리다(빈 폴더는 보이지 않는다 — 22.8절 한계). 처음에는 첫 뿌리를 고른다. 오류:
    // 색인 ListUnder의 오류, 할당 실패(실패하면 모델은 빈 상태다).
    Result<void> Rebuild(EditorAssetSession& session) noexcept;

    // folder를 고르고 그 바로 아래 에셋 목록을 다시 모은다. 오류: 모르는 번호 InvalidArgument,
    // ListUnder 오류, 할당 실패(목록은 빈 상태다).
    Result<void> SelectFolder(EditorAssetSession& session, uint32 folder) noexcept;

    usize RootCount() const noexcept {
        return roots_.Size();
    }

    uint32 RootAt(usize index) const noexcept {
        return roots_[index];
    }

    usize FolderCount() const noexcept {
        return folders_.Size();
    }

    // 번호의 폴더다(모르는 번호는 null).
    const AssetBrowserFolder* Folder(uint32 folder) const noexcept;

    // 논리 경로(대소문자 무시 — 비교 키)로 폴더 번호를 찾는다(없으면 AssetBrowserNoFolder).
    uint32 FindFolderByPath(StringView path) const noexcept;

    // 목록 부품 키(AssetBrowserFolder::viewKey)로 폴더 번호를 찾는다(없으면 AssetBrowserNoFolder).
    uint32 FindFolderByViewKey(uint64 viewKey) const noexcept;

    uint32 SelectedFolder() const noexcept {
        return selected_;
    }

    usize ItemCount() const noexcept {
        return items_.Size();
    }

    const AssetBrowserItem& ItemAt(usize index) const noexcept {
        return *items_[index];
    }

private:
    // key 폴더를 찾거나 만든다(parent의 자식으로).
    Result<uint32> FindOrAddFolder(StringView path, StringView key, uint32 parent) noexcept;
    Result<void> CollectItems(EditorAssetSession& session) noexcept;
    void SortChildren() noexcept;
    void Clear() noexcept;

    Allocator& allocator_;
    Array<UniquePtr<AssetBrowserFolder>> folders_;
    Array<uint32> roots_;
    // 비교 키 → 폴더 번호다(키 view는 folders_ 항목의 문자열 — UniquePtr라 주소가 바뀌지 않는다).
    HashMap<StringView, uint32> folderIndex_;
    // 목록 부품 키 → 폴더 번호다.
    HashMap<uint64, uint32> viewKeyIndex_;
    Array<UniquePtr<AssetBrowserItem>> items_;
    uint32 selected_ = AssetBrowserNoFolder;
};

} // namespace rocks::editor
