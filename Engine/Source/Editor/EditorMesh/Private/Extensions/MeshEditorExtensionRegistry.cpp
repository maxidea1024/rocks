#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshEditorExtensionRegistry.h"

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks::editor {

MeshEditorExtensionRegistry::MeshEditorExtensionRegistry(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

MeshEditorExtensionRegistry::~MeshEditorExtensionRegistry() noexcept {
    if (!entries_.IsEmpty()) {
        Log::Fatal(LogEditorMesh,
                   "{Count} mesh editor extensions were still registered when the mesh editors "
                   "ended (first: {Name})",
                   entries_.Size(), entries_[0]->name.View());
    }
}

Result<MeshEditorExtensionToken>
MeshEditorExtensionRegistry::Register(MeshEditorExtensionDesc&& desc) noexcept {
    if (desc.name.IsEmpty() || !desc.make.IsBound()) {
        return Result<MeshEditorExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->name.View() == desc.name) {
            return Result<MeshEditorExtensionToken>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<MeshEditorExtensionToken>::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    if (auto named = entry.name.TryAssign(desc.name); !named) {
        return Result<MeshEditorExtensionToken>::Failure(named.Error());
    }

    entry.lease = Move(desc.lease);
    entry.handle = nextHandle_;
    entry.make = Move(desc.make);
    if (auto added = entries_.TryPushBack(Move(made.Value())); !added) {
        return Result<MeshEditorExtensionToken>::Failure(added.Error());
    }

    return Result<MeshEditorExtensionToken>::Success(
        MeshEditorExtensionToken(*this, nextHandle_++));
}

void MeshEditorExtensionRegistry::SetOnRemoved(Delegate<void(uint64)>&& removed) noexcept {
    removed_ = Move(removed);
}

void MeshEditorExtensionRegistry::Release(uint64 handle) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index]->handle != handle) {
            continue;
        }

        // 항목(코드 lease)은 창들이 확장을 부순 뒤에 놓는다.
        const UniquePtr<Entry> removed = Move(entries_[index]);
        (void)entries_.TryRemoveAt(index, 1);
        removed_.ExecuteIfBound(handle);
        return;
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
