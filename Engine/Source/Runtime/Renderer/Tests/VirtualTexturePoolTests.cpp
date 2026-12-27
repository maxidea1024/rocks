#include <Core/Memory/SystemAllocator.h>
#include <Renderer/VirtualTexturePool.h>
#include <TestSupport/Test.h>

// 가상 텍스처 물리 풀 시험이다(Docs/Design/VirtualTexture 3.2절, 10.2절).
using namespace rocks;
using namespace rocks::render;

namespace virtual_texture_pool_tests_file {

constexpr VirtualTextureId Owner{SlotHandle{0, 1}};

// 모든 타일을 frame에 쓴 것으로 채운다.
void Fill(VirtualTexturePool& pool, uint32 count, uint64 frame) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        const uint32 tile = pool.TakeFree();
        CHECK(tile != VirtualTexturePool::NoTile);
        pool.Assign(tile, Owner, {0, index, 0}, frame, false);
    }
}

} // namespace virtual_texture_pool_tests_file

using namespace virtual_texture_pool_tests_file;

TEST(VirtualTexturePoolRejectsBadSizes) {
    SystemAllocator allocator;
    VirtualTexturePool pool(allocator);
    CHECK(pool.Reset(0, 4).Error() == ErrorCode::InvalidArgument);
    CHECK(pool.Reset(4, 0).Error() == ErrorCode::InvalidArgument);
    // 0번 타일은 쓰지 않으므로 하나뿐인 풀은 쓸 수 없다.
    CHECK(pool.Reset(1, 1).Error() == ErrorCode::InvalidArgument);
    CHECK(pool.Reset(VirtualTexturePool::MaxTilesPerAxis + 1, 1).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(pool.Capacity() == 0);
    CHECK(pool.TakeFree() == VirtualTexturePool::NoTile);
}

TEST(VirtualTexturePoolHandsOutEveryTileButZero) {
    SystemAllocator allocator;
    VirtualTexturePool pool(allocator);
    REQUIRE(pool.Reset(3, 2).IsOk());
    CHECK(pool.Capacity() == 5);
    for (uint32 expected = 1; expected <= 5; ++expected) {
        CHECK(pool.TakeFree() == expected);
    }

    CHECK(pool.TakeFree() == VirtualTexturePool::NoTile);
    CHECK(pool.UsedCount() == 5);
    CHECK(pool.TileX(4) == 1);
    CHECK(pool.TileY(4) == 1);
}

TEST(VirtualTexturePoolEvictsLeastRecentlyUsedThenFinerLevel) {
    SystemAllocator allocator;
    VirtualTexturePool pool(allocator);
    REQUIRE(pool.Reset(5, 1).IsOk());
    const uint32 levels[] = {2, 0, 0, 1};
    for (uint32 index = 0; index < 4; ++index) {
        pool.Assign(pool.TakeFree(), Owner, {levels[index], index, 0}, 10, false);
    }

    // 문턱 안에서 쓴 타일은 빼지 않는다.
    CHECK(pool.FindVictim(25, 15) == VirtualTexturePool::NoTile);
    // 같은 때에 썼으면 자세한 level, 그다음 작은 번호다.
    CHECK(pool.FindVictim(26, 15) == 2);
    pool.Touch(2, 20);
    pool.Touch(3, 20);
    CHECK(pool.FindVictim(40, 15) == 4);
    // 오래된 것이 먼저다.
    pool.Touch(4, 21);
    pool.Touch(1, 22);
    CHECK(pool.FindVictim(40, 15) == 2);
}

TEST(VirtualTexturePoolNeverEvictsLockedOrJustDrawnTiles) {
    SystemAllocator allocator;
    VirtualTexturePool pool(allocator);
    REQUIRE(pool.Reset(3, 1).IsOk());
    pool.Assign(pool.TakeFree(), Owner, {4, 0, 0}, 0, true);
    pool.Assign(pool.TakeFree(), Owner, {0, 0, 0}, 0, false);
    CHECK(pool.LockedCount() == 1);
    CHECK(pool.FindVictim(100, 0) == 2);
    // 쓰지 않은 지 오래여도 이 프레임에 그린 타일은 남긴다.
    pool.MarkProduced(2, 100);
    CHECK(pool.FindVictim(100, 0) == VirtualTexturePool::NoTile);
    // 엄한 문턱에서 없었던 것이 느슨한 문턱의 답을 막지 않는다.
    CHECK(pool.FindVictim(110, 200) == VirtualTexturePool::NoTile);
    CHECK(pool.FindVictim(110, 0) == 2);
    CHECK(pool.FindVictim(101, 0) == 2);
    pool.Release(1);
    CHECK(pool.LockedCount() == 0);
}

TEST(VirtualTexturePoolKeepsTheStrongestAndOldestDirtyMark) {
    SystemAllocator allocator;
    VirtualTexturePool pool(allocator);
    REQUIRE(pool.Reset(3, 1).IsOk());
    Fill(pool, 2, 0);
    pool.MarkDirty(1, VirtualTextureDirty::None, 5);
    CHECK(pool.DirtyCount() == 0);
    pool.MarkDirty(1, VirtualTextureDirty::Normal, 5);
    pool.MarkDirty(1, VirtualTextureDirty::High, 7);
    pool.MarkDirty(1, VirtualTextureDirty::Normal, 9);
    CHECK(pool.DirtyCount() == 1);
    CHECK(pool.Tile(1).dirty == VirtualTextureDirty::High);
    CHECK(pool.Tile(1).dirtyFrame == 5);
    pool.MarkProduced(1, 10);
    CHECK(pool.DirtyCount() == 0);
    CHECK(pool.Tile(1).producedFrame == 10);
    pool.MarkDirty(2, VirtualTextureDirty::Normal, 11);
    pool.Release(2);
    CHECK(pool.DirtyCount() == 0);
    CHECK(pool.TakeFree() == 2);
}

TEST(VirtualTexturePoolRaisesMipBiasWhenItIsCrowded) {
    SystemAllocator allocator;
    VirtualTexturePool pool(allocator);
    REQUIRE(pool.Reset(11, 1).IsOk());
    Fill(pool, 10, 0);
    pool.UpdateResidency(1, 15);
    const float first = pool.MipBias();
    CHECK(first > 0.0f);
    // 같은 프레임에는 한 번만 바뀐다(여러 장면이 부른다).
    pool.UpdateResidency(1, 15);
    CHECK(pool.MipBias() == first);
    uint64 frame = 2;
    for (; frame < 2000; ++frame) {
        for (uint32 tile = 1; tile <= 10; ++tile) {
            pool.Touch(tile, frame);
        }

        pool.UpdateResidency(frame, 15);
    }

    CHECK(pool.MipBias() == 4.0f);
    // 쓰는 타일이 줄면 다시 내려간다.
    for (const uint64 end = frame + 2000; frame < end; ++frame) {
        pool.UpdateResidency(frame, 15);
    }

    CHECK(pool.MipBias() == 0.0f);
}

TEST(VirtualTexturePoolDropsMipBiasWhenLocksFillIt) {
    SystemAllocator allocator;
    VirtualTexturePool pool(allocator);
    REQUIRE(pool.Reset(11, 1).IsOk());
    Fill(pool, 3, 0);
    for (uint32 index = 0; index < 7; ++index) {
        pool.Assign(pool.TakeFree(), Owner, {3, index, 0}, 0, true);
    }

    // 7/10이 잠겨 있다. bias를 올려도 자리가 나지 않으므로 쓰지 않는다.
    pool.UpdateResidency(1, 15);
    CHECK(pool.MipBias() == 0.0f);
}
