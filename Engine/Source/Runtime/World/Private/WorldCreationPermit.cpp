#include <World/World.h>
#include <World/WorldCreationPermit.h>

namespace rocks {

WorldCreationPermit::WorldCreationPermit(WorldCreationPermit&& other) noexcept
    : world_(other.world_) {
    other.world_ = nullptr;
}

WorldCreationPermit& WorldCreationPermit::operator=(WorldCreationPermit&& other) noexcept {
    if (this != &other) {
        Release();
        world_ = other.world_;
        other.world_ = nullptr;
    }

    return *this;
}

WorldCreationPermit::~WorldCreationPermit() noexcept {
    Release();
}

Result<UniquePtr<ConstructionContext>>
WorldCreationPermit::CreateContext(Allocator& allocator) const noexcept {
    if (world_ == nullptr) {
        return Result<UniquePtr<ConstructionContext>>::Failure(ErrorCode::InvalidArgument);
    }

    return UniquePtr<ConstructionContext>::TryMake(allocator, world_->objects_, world_->Access(),
                                                   world_->CreationKey());
}

const void* WorldCreationPermit::CreationKey() const noexcept {
    return world_ != nullptr ? world_->CreationKey() : nullptr;
}

void WorldCreationPermit::Release() noexcept {
    if (world_ != nullptr) {
        --world_->externalPermits_;
        world_ = nullptr;
    }
}

} // namespace rocks
