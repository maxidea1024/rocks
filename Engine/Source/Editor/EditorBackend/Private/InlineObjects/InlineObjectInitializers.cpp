#include <EditorBackend/InlineObjects/InlineObjectInitializers.h>

#include <Meta/TypeSchema.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor {

InlineObjectInitializers::InlineObjectInitializers(Allocator& allocator) noexcept
    : entries_(allocator) {
}

const InlineObjectInitializers::Entry* InlineObjectInitializers::Find(TypeId type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.type == type) {
            return &entry;
        }
    }

    return nullptr;
}

Result<uint64> InlineObjectInitializers::Register(TypeId type,
                                                  InlineObjectInitializer&& initializer) noexcept {
    if (type == TypeId{} || !initializer.IsBound()) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(type) != nullptr) {
        return Result<uint64>::Failure(ErrorCode::AlreadyExists);
    }

    const uint64 handle = nextHandle_;
    if (auto added = entries_.TryPushBack({handle, type, Move(initializer)}); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    ++nextHandle_;
    return Result<uint64>::Success(handle);
}

void InlineObjectInitializers::Unregister(uint64 handle) noexcept {
    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at].handle == handle) {
            (void)entries_.TryRemoveAt(at);
            return;
        }
    }
}

Result<void> InlineObjectInitializers::Run(const InlineObjectInitializerArgs& args) const noexcept {
    if (entries_.IsEmpty()) {
        return Result<void>::Success();
    }

    auto lease = args.registry.AcquireType(args.access, args.object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    // 파생에서 기반으로 모은 뒤 거꾸로 부른다.
    Array<const Entry*> found(entries_.GetAllocator());
    for (TypeId type = lease.Value().Id(); type != TypeId{};) {
        if (const Entry* entry = Find(type); entry != nullptr) {
            if (auto added = found.TryPushBack(entry); !added) {
                return added;
            }
        }

        auto level = args.registry.Types().Acquire(type);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        type = level.Value().Schema().baseType;
    }

    for (usize at = found.Size(); at > 0; --at) {
        if (auto done = found[at - 1]->initializer.Execute(args); !done) {
            return done;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
