#include <EditorBackend/WorldEditing/ActorFolderTree.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <World/Level.generated.h>

namespace rocks::editor {

namespace {

// 부모 따라가기의 폴더 상태다.
enum class FolderVisit : uint8 {
    New,
    // 지금 따라가는 길 위에 있다(다시 만나면 고리다).
    Walking,
    Done
};

} // namespace

ActorFolderTree::ActorFolderTree(Allocator& allocator) noexcept
    : folders_(allocator), indexes_(allocator), firstIssue_(allocator) {
}

void ActorFolderTree::Clear() noexcept {
    folders_.Clear();
    indexes_.Clear();
    firstIssue_.Clear();
    issues_ = 0;
}

Result<void> ActorFolderTree::Read(World& world, ObjectHandle level) noexcept {
    Clear();
    auto read = world.With<Level>(level.IsNull() ? world.PersistentLevel() : level,
                                  [this](Level& value) noexcept { return Fill(value.Folders()); });
    if (read) {
        read = RepairParents();
    }

    if (!read) {
        Clear();
    }

    return read;
}

Result<void> ActorFolderTree::Fill(Span<const LevelFolder> stored) noexcept {
    if (auto reserved = folders_.TryReserve(stored.Size()); !reserved) {
        return reserved;
    }

    for (const LevelFolder& folder : stored) {
        if (folder.id == Guid{} || indexes_.Contains(folder.id)) {
            if (auto noted = NoteIssue(folder.label.View()); !noted) {
                return noted;
            }

            continue;
        }

        LevelFolder copy(folders_.GetAllocator());
        copy.id = folder.id;
        copy.parent = folder.parent;
        if (auto assigned = copy.label.TryAssign(folder.label.View()); !assigned) {
            return assigned;
        }

        auto indexed = indexes_.Insert(folder.id, static_cast<uint32>(folders_.Size()));
        if (!indexed) {
            return Result<void>::Failure(indexed.Error());
        }

        if (auto pushed = folders_.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ActorFolderTree::NoteIssue(StringView label) noexcept {
    ++issues_;
    return issues_ == 1 ? firstIssue_.TryAssign(label) : Result<void>::Success();
}

Result<void> ActorFolderTree::RepairParents() noexcept {
    Array<FolderVisit> visits(folders_.GetAllocator());
    if (auto sized = visits.TryResize(folders_.Size()); !sized) {
        return sized;
    }

    for (FolderVisit& visit : visits) {
        visit = FolderVisit::New;
    }

    for (usize start = 0; start < folders_.Size(); ++start) {
        usize at = start;
        while (visits[at] == FolderVisit::New) {
            visits[at] = FolderVisit::Walking;
            LevelFolder& folder = folders_[at];
            if (folder.parent == Guid{}) {
                break;
            }

            const uint32* parent = indexes_.Find(folder.parent);
            if (parent == nullptr || visits[*parent] == FolderVisit::Walking) {
                folder.parent = Guid{};
                if (auto noted = NoteIssue(folder.label.View()); !noted) {
                    return noted;
                }

                break;
            }

            at = *parent;
        }

        // 따라온 길을 끝난 것으로 둔다.
        at = start;
        while (visits[at] == FolderVisit::Walking) {
            visits[at] = FolderVisit::Done;
            const uint32* parent = indexes_.Find(folders_[at].parent);
            if (parent == nullptr) {
                break;
            }

            at = *parent;
        }
    }

    return Result<void>::Success();
}

const LevelFolder* ActorFolderTree::Find(const Guid& id) const noexcept {
    const uint32* index = indexes_.Find(id);
    return index != nullptr ? &folders_[*index] : nullptr;
}

bool ActorFolderTree::IsInside(const Guid& id, const Guid& ancestor) const noexcept {
    if (ancestor == Guid{}) {
        return true;
    }

    // 고리는 읽을 때 끊었으므로 끝난다.
    for (const LevelFolder* at = Find(id); at != nullptr; at = Find(at->parent)) {
        if (at->id == ancestor) {
            return true;
        }
    }

    return false;
}

const LevelFolder* ActorFolderTree::FindChild(const Guid& parent, StringView label,
                                              const Guid& ignore) const noexcept {
    for (const LevelFolder& folder : folders_) {
        if (folder.parent == parent && folder.id != ignore &&
            EqualsIgnoringAsciiCase(folder.label.View(), label)) {
            return &folder;
        }
    }

    return nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
