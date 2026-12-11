#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>

#include <Core/Diagnostics/Log.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor {

namespace {

// 부모 사슬을 걷는 단계 상한이다(등록부가 순환을 거절하지만 깨진 스키마에서 멈추지 않게).
constexpr uint32 AssetKindBaseWalkLimit = 64;

} // namespace

AssetKindRegistry::AssetKindRegistry(Allocator& allocator, TypeRegistry* types) noexcept
    : entries_(allocator), types_(types) {
}

AssetKindRegistry::~AssetKindRegistry() noexcept {
    if (!entries_.IsEmpty() || fallbackHandle_ != 0) {
        Log::Error(LogEditorFramework,
                   "The asset kind registry ended with {Count} registrations still held",
                   entries_.Size() + (fallbackHandle_ != 0 ? 1 : 0));
    }
}

Result<AssetKindToken> AssetKindRegistry::Register(AssetKindDesc&& desc) noexcept {
    if (desc.type == TypeId{} || desc.displayName.IsEmpty()) {
        return Result<AssetKindToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindExact(desc.type) != nullptr) {
        return Result<AssetKindToken>::Failure(ErrorCode::AlreadyExists);
    }

    const uint64 handle = nextHandle_++;
    Entry entry{.handle = handle, .desc = Move(desc)};
    if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
        return Result<AssetKindToken>::Failure(pushed.Error());
    }

    ++revision_;
    return Result<AssetKindToken>::Success(AssetKindToken(*this, handle));
}

const AssetKindDesc* AssetKindRegistry::Find(TypeId type) const noexcept {
    TypeId current = type;
    for (uint32 step = 0; step < AssetKindBaseWalkLimit && current != TypeId{}; ++step) {
        if (const AssetKindDesc* found = FindExact(current)) {
            return found;
        }

        if (types_ == nullptr) {
            return nullptr;
        }

        auto lease = types_->Acquire(current);
        if (!lease) {
            return nullptr;
        }

        current = lease.Value().Schema().baseType;
    }

    return nullptr;
}

const AssetKindDesc* AssetKindRegistry::FindExact(TypeId type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.desc.type == type) {
            return &entry.desc;
        }
    }

    return nullptr;
}

Result<AssetKindToken> AssetKindRegistry::SetFallbackOpener(AssetOpener&& open,
                                                            ModuleLease lease) noexcept {
    if (!open.IsBound()) {
        return Result<AssetKindToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (fallbackHandle_ != 0) {
        return Result<AssetKindToken>::Failure(ErrorCode::AlreadyExists);
    }

    fallback_ = Move(open);
    fallbackLease_ = Move(lease);
    fallbackHandle_ = nextHandle_++;
    ++revision_;
    return Result<AssetKindToken>::Success(AssetKindToken(*this, fallbackHandle_));
}

const AssetOpener* AssetKindRegistry::OpenerFor(TypeId type) const noexcept {
    const AssetKindDesc* kind = Find(type);
    if (kind == nullptr) {
        return nullptr;
    }

    if (kind->open.IsBound()) {
        return &kind->open;
    }

    return fallback_.IsBound() ? &fallback_ : nullptr;
}

bool AssetKindRegistry::CanOpen(TypeId type) const noexcept {
    return OpenerFor(type) != nullptr;
}

Result<void> AssetKindRegistry::Open(TypeId type, AssetId id) noexcept {
    const AssetOpener* open = OpenerFor(type);
    if (open == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return open->Execute(id);
}

void AssetKindRegistry::Release(uint64 handle) noexcept {
    if (handle != 0 && handle == fallbackHandle_) {
        fallback_ = {};
        fallbackLease_ = {};
        fallbackHandle_ = 0;
        ++revision_;
        return;
    }

    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at].handle == handle) {
            (void)entries_.TryRemoveAt(at);
            ++revision_;
            return;
        }
    }
}

} // namespace rocks::editor
