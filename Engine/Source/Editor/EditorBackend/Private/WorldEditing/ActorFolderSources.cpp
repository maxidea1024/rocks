#include <EditorBackend/WorldEditing/ActorFolderSources.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashSet.h>
#include <Core/Hash/TypeHash.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/ActorFolderTree.h>

namespace rocks::editor {

namespace {

// chosen에 넣고 처음 본 것이면 kept 뒤에 더한다.
template <typename T>
Result<void> AddOnce(const T& value, HashSet<T>& chosen, Array<T>& kept) noexcept {
    auto added = chosen.Add(value);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return added.Value() == InsertOutcome::Inserted ? kept.TryPushBack(value)
                                                    : Result<void>::Success();
}

} // namespace

ActorFolderSources::ActorFolderSources(Allocator& allocator) noexcept
    : allocator_(allocator), actors_(allocator), folders_(allocator) {
}

Result<void> ActorFolderSources::Gather(World& world, const ActorFolderTree& tree,
                                        Span<const ObjectHandle> actors,
                                        Span<const Guid> folders) noexcept {
    actors_.Clear();
    folders_.Clear();
    auto gathered = GatherActors(world, actors);
    if (gathered) {
        gathered = GatherFolders(tree, folders);
    }

    if (!gathered) {
        actors_.Clear();
        folders_.Clear();
    }

    return gathered;
}

Result<void> ActorFolderSources::GatherActors(World& world,
                                              Span<const ObjectHandle> actors) noexcept {
    HashSet<ObjectHandle> chosen(allocator_);
    Array<ObjectHandle> unique(allocator_);
    for (const ObjectHandle actor : actors) {
        if (auto added = AddOnce(actor, chosen, unique); !added) {
            return added;
        }
    }

    for (const ObjectHandle actor : unique) {
        bool covered = false;
        for (ObjectHandle at = AttachParentActor(world, actor); !covered && !at.IsNull();
             at = AttachParentActor(world, at)) {
            covered = chosen.Contains(at);
        }

        if (covered) {
            continue;
        }

        if (auto pushed = actors_.TryPushBack(actor); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ActorFolderSources::GatherFolders(const ActorFolderTree& tree,
                                               Span<const Guid> folders) noexcept {
    HashSet<Guid> chosen(allocator_);
    Array<Guid> unique(allocator_);
    for (const Guid& folder : folders) {
        if (auto added = AddOnce(folder, chosen, unique); !added) {
            return added;
        }
    }

    for (const Guid& folder : unique) {
        const LevelFolder* self = tree.Find(folder);
        bool covered = false;
        for (const LevelFolder* at = self != nullptr ? tree.Find(self->parent) : nullptr;
             !covered && at != nullptr; at = tree.Find(at->parent)) {
            covered = chosen.Contains(at->id);
        }

        if (covered) {
            continue;
        }

        if (auto pushed = folders_.TryPushBack(folder); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
