#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::render {

// 거리장 atlas의 배치다. brick은 X·Y로 128개씩 놓인다.
inline constexpr uint32 MeshDistanceFieldAtlasBricksPerAxis = 128;
inline constexpr uint32 MeshDistanceFieldAtlasBricksPerSlice =
    MeshDistanceFieldAtlasBricksPerAxis * MeshDistanceFieldAtlasBricksPerAxis;

// brick 수가 들어가는 atlas 깊이(brick 단위)다(UE AllocateDistanceFieldBrickAtlas): 32까지는 2의
// 거듭제곱, 그 위는 4의 배수로 올린다. 0개면 0이다.
ROCKS_RENDERER_API uint32 MeshDistanceFieldAtlasDepth(uint32 bricks) noexcept;

// 거리장 atlas의 brick 할당자다(Docs/Design/Renderer 37.5b절 3.3 — UE
// FDistanceFieldBlockAllocator). brick 16개 묶음으로 주고, 놓은 묶음은 나중에 놓은 것부터 다시
// 준다.
//
// 사용 예(렌더 lane):
//   Array<uint32> blocks(allocator);
//   if (atlas.Allocate(brickCount, blocks)) {
//       const uint32 first = MeshDistanceFieldAtlasAllocator::BrickAt(blocks.View(), 0);
//   }
//   atlas.Free(blocks);
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API MeshDistanceFieldAtlasAllocator {
public:
    static constexpr uint32 BlockBricks = 16;

    explicit MeshDistanceFieldAtlasAllocator(Allocator& allocator) noexcept;

    // brick 상한을 정한다(묶음 단위로 내린다). 이미 준 것은 그대로다.
    void SetCapacity(uint32 bricks) noexcept;

    // bricks개가 들어갈 묶음을 blocks 끝에 붙인다. 오류: 상한을 넘으면 CapacityExceeded, 할당
    // 실패(모두 그대로).
    Result<void> Allocate(uint32 bricks, Array<uint32>& blocks) noexcept;

    // 묶음을 모두 놓고 blocks를 비운다. 할당하지 않는다.
    void Free(Array<uint32>& blocks) noexcept;

    // 묶음 목록에서 index번 brick의 atlas 번호다.
    static uint32 BrickAt(Span<const uint32> blocks, uint32 index) noexcept {
        return blocks[index / BlockBricks] * BlockBricks + index % BlockBricks;
    }

    // bricks개에 쓰는 묶음이 차지하는 brick 수다.
    static constexpr uint32 BlockBricksOf(uint32 bricks) noexcept {
        return (bricks + BlockBricks - 1) / BlockBricks * BlockBricks;
    }

    // 묶음이 차지한 brick 수와, 한 번이라도 준 묶음까지의 brick 수(atlas 깊이의 근거)다.
    uint32 AllocatedBricks() const noexcept {
        return (highWater_ - static_cast<uint32>(free_.Size())) * BlockBricks;
    }

    uint32 HighWaterBricks() const noexcept {
        return highWater_ * BlockBricks;
    }

    uint32 CapacityBricks() const noexcept {
        return capacity_ * BlockBricks;
    }

private:
    Array<uint32> free_;
    uint32 highWater_ = 0;
    uint32 capacity_ = 0;
};

} // namespace rocks::render
