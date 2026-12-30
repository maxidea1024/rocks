#include <Renderer/MeshDistanceFieldAtlasAllocator.h>

namespace rocks::render {

namespace {

constexpr uint32 PowerOfTwoAtlasDepth = 32;
constexpr uint32 AtlasDepthStep = 4;

} // namespace

uint32 MeshDistanceFieldAtlasDepth(uint32 bricks) noexcept {
    const uint32 slices = bricks / MeshDistanceFieldAtlasBricksPerSlice +
                          (bricks % MeshDistanceFieldAtlasBricksPerSlice != 0 ? 1u : 0u);
    if (slices == 0) {
        return 0;
    }

    if (slices > PowerOfTwoAtlasDepth) {
        return (slices + AtlasDepthStep - 1) / AtlasDepthStep * AtlasDepthStep;
    }

    uint32 depth = 1;
    while (depth < slices) {
        depth *= 2;
    }

    return depth;
}

MeshDistanceFieldAtlasAllocator::MeshDistanceFieldAtlasAllocator(Allocator& allocator) noexcept
    : free_(allocator) {
}

void MeshDistanceFieldAtlasAllocator::SetCapacity(uint32 bricks) noexcept {
    capacity_ = bricks / BlockBricks;
}

Result<void> MeshDistanceFieldAtlasAllocator::Allocate(uint32 bricks,
                                                       Array<uint32>& blocks) noexcept {
    const uint32 count = BlockBricksOf(bricks) / BlockBricks;
    const uint32 reused = count < free_.Size() ? count : static_cast<uint32>(free_.Size());
    const uint32 added = count - reused;
    if (added != 0 && (highWater_ >= capacity_ || added > capacity_ - highWater_)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 놓을 때 할당하지 않도록 빈 묶음 목록이 모든 묶음을 담을 자리를 먼저 잡는다.
    if (auto reserved = free_.TryEnsureCapacity(highWater_ + added); !reserved) {
        return reserved;
    }

    if (auto reserved = blocks.TryEnsureCapacity(blocks.Size() + count); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < reused; ++index) {
        (void)blocks.TryPushBack(free_.Last());
        (void)free_.TryPopBack();
    }

    for (uint32 index = 0; index < added; ++index) {
        (void)blocks.TryPushBack(highWater_++);
    }

    return Result<void>::Success();
}

void MeshDistanceFieldAtlasAllocator::Free(Array<uint32>& blocks) noexcept {
    for (const uint32 block : blocks) {
        (void)free_.TryPushBack(block);
    }

    blocks.Clear();
}

} // namespace rocks::render
