#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/AssetOpenRegistry.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

AssetOpenRegistry::AssetOpenRegistry(Allocator& allocator) noexcept : entries_(allocator) {
}

AssetOpenRegistry::~AssetOpenRegistry() noexcept {
    if (!entries_.IsEmpty()) {
        Log::Error(LogEditorFramework,
                   "The asset opener registry ended with {Count} registrations still held",
                   entries_.Size());
    }
}

Result<AssetOpenToken> AssetOpenRegistry::Register(AssetOpenerDesc&& desc) noexcept {
    if (desc.type == TypeId{} || !desc.open.IsBound()) {
        return Result<AssetOpenToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(desc.type) != nullptr) {
        return Result<AssetOpenToken>::Failure(ErrorCode::AlreadyExists);
    }

    const uint64 handle = nextHandle_++;
    Entry entry{.handle = handle, .desc = Move(desc)};
    if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
        return Result<AssetOpenToken>::Failure(pushed.Error());
    }

    return Result<AssetOpenToken>::Success(AssetOpenToken(*this, handle));
}

bool AssetOpenRegistry::CanOpen(TypeId type) const noexcept {
    return Find(type) != nullptr;
}

Result<void> AssetOpenRegistry::Open(TypeId type, AssetId id) noexcept {
    const Entry* entry = Find(type);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return entry->desc.open.Execute(id);
}

void AssetOpenRegistry::Release(uint64 handle) noexcept {
    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at].handle == handle) {
            (void)entries_.TryRemoveAt(at);
            return;
        }
    }
}

const AssetOpenRegistry::Entry* AssetOpenRegistry::Find(TypeId type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.desc.type == type) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace rocks::editor
