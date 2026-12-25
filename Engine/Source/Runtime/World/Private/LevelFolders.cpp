#include <World/Level.generated.h>

#include <Base/Compiler.h>

// Level의 Actor 폴더 목록이다(Docs/Design/RocksStrata 46.3절). 규칙 검사(이름 겹침·고리)는 편집
// 명령(EditorBackend ActorFolders)이 한다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

LevelFolder* Level::FindMutableFolder(const Guid& id) noexcept {
    for (LevelFolder& folder : folders_) {
        if (folder.id == id) {
            return &folder;
        }
    }

    return nullptr;
}

const LevelFolder* Level::FindFolder(const Guid& id) const noexcept {
    for (const LevelFolder& folder : folders_) {
        if (folder.id == id) {
            return &folder;
        }
    }

    return nullptr;
}

Result<void> Level::AddFolder(const Guid& id, StringView label, const Guid& parent) noexcept {
    if (id == Guid{} || label.ByteCount() > Actor::MaxLabelBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindFolder(id) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (folders_.Size() >= MaxLevelFolders) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    LevelFolder folder(folders_.GetAllocator());
    folder.id = id;
    folder.parent = parent;
    if (auto assigned = folder.label.TryAssign(label); !assigned) {
        return assigned;
    }

    return folders_.TryPushBack(Move(folder));
}

Result<void> Level::SetFolderLabel(const Guid& id, StringView label) noexcept {
    if (label.ByteCount() > Actor::MaxLabelBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    LevelFolder* folder = FindMutableFolder(id);
    return folder != nullptr ? folder->label.TryAssign(label)
                             : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> Level::SetFolderParent(const Guid& id, const Guid& parent) noexcept {
    LevelFolder* folder = FindMutableFolder(id);
    if (folder == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    folder->parent = parent;
    return Result<void>::Success();
}

Result<void> Level::RemoveFolder(const Guid& id) noexcept {
    for (usize index = 0; index < folders_.Size(); ++index) {
        if (folders_[index].id == id) {
            return folders_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
