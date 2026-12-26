// 지형 텍스처의 바뀐 사각형 올리기 시험이다(Docs/Design/Terrain 14.7.3절 TN5e3): 달라진 texel만
// 올림, 실패한 사각형을 이어서 올림, 연결이 바뀌면 사슬 전체로 다시 만듦, 늘 렌더 쪽 = CPU 사슬.
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/TerrainAllocator.h>
#include <TestSupport/Test.h>

#include "TerrainRenderSendScene.h"

namespace rocks::test::terrain_render_texture_tests_file {

using namespace rocks::test::terrain_render_send;

namespace {

constexpr int32 TextureRegionTexels = 8;
constexpr int32 TextureMips = 4;
constexpr uint32 TextureRounds = 200;
constexpr usize TextureTexelBytes = TerrainRenderTexture::BytesPerTexel;

// 16 × 8 텍스처(영역 둘)와 그 렌더 장면이다.
struct TextureScene {
    TextureScene() noexcept {
        const IntVec2 size(TextureRegionTexels * 2, TextureRegionTexels);
        Array<uint8> chain(TerrainAllocator());
        if (!chain.TryResize(TerrainRenderTexture::MipChainByteSize(size, TextureMips)) ||
            !region.TryResize(TerrainRenderTexture::MipChainByteSize(
                IntVec2(TextureRegionTexels, TextureRegionTexels), TextureMips))) {
            return;
        }

        auto made = TerrainRenderTexture::Create(size, TextureMips, Move(chain));
        if (!made) {
            return;
        }

        texture = Move(made.Value());
        scene.Connect();
        ready = texture->Acquire(scene).IsOk();
    }

    // region 사슬에서 mip의 texel (x, y) 첫 byte다.
    uint8& Texel(int32 mip, int32 x, int32 y) noexcept {
        const usize start = TerrainRenderTexture::MipChainByteSize(
            IntVec2(TextureRegionTexels, TextureRegionTexels), mip);
        const usize side = static_cast<usize>(TextureRegionTexels >> mip);
        return region[start +
                      (static_cast<usize>(y) * side + static_cast<usize>(x)) * TextureTexelBytes];
    }

    Result<void> Update(int32 column) noexcept {
        return texture->UpdateRegion(&scene, IntVec2(TextureRegionTexels * column, 0),
                                     TextureRegionTexels, region.View());
    }

    SendFakeScene scene;
    SharedPtr<TerrainRenderTexture> texture;
    Array<uint8> region{TerrainAllocator()};
    bool ready = false;
};

} // namespace

TEST(Terrain_RenderTextureUploadsChangedRectangles) {
    TextureScene rig;
    REQUIRE(rig.ready);
    // 값이 같으면 부르지 않는다.
    REQUIRE(rig.Update(1));
    CHECK(rig.scene.Count(SendCall::UpdateRegion) == 0);

    // mip 0의 두 texel을 감싸는 3 × 4 사각형과 mip 2의 texel 하나만 올린다.
    rig.Texel(0, 2, 1) = 7;
    rig.Texel(0, 4, 4) = 8;
    rig.Texel(2, 1, 0) = 9;
    REQUIRE(rig.Update(1));
    CHECK(rig.scene.Count(SendCall::UpdateRegion) == 2 && rig.scene.uploadedTexels == 3 * 4 + 1);
    CHECK(rig.scene.HasContentOf(*rig.texture));

    // 폭 전체가 바뀌지 않은 행은 빠진다. 첫 영역에는 같은 값을 처음 쓴다.
    const usize before = rig.scene.uploadedTexels;
    REQUIRE(rig.Update(0));
    CHECK(rig.scene.uploadedTexels == before + 3 * 4 + 1);
    CHECK(rig.scene.HasContentOf(*rig.texture) && rig.scene.badRegions == 0);
    rig.texture->Release(&rig.scene, rig.scene.ConnectionSerial());
}

// 올리지 못한 사각형은 다음 갱신이 다른 영역이어도 함께 올린다. 연결이 바뀌면 새 텍스처가 사슬
// 전체를 받으므로 남은 사각형을 버린다.
TEST(Terrain_RenderTextureKeepsFailedRectangles) {
    TextureScene rig;
    REQUIRE(rig.ready);
    rig.Texel(0, 0, 0) = 1;
    rig.Texel(1, 0, 0) = 2;
    rig.scene.failRegionMip = 0;
    CHECK(rig.Update(0).Error() == ErrorCode::OutOfMemory);
    CHECK(rig.scene.uploadedTexels == 0 && !rig.scene.HasContentOf(*rig.texture));
    rig.scene.failRegionMip = -1;
    rig.Texel(0, 0, 0) = 0;
    rig.Texel(1, 0, 0) = 0;
    REQUIRE(rig.Update(1));
    CHECK(rig.scene.uploadedTexels == 2 && rig.scene.HasContentOf(*rig.texture));

    rig.Texel(0, 3, 3) = 4;
    rig.scene.failRegionMip = 0;
    CHECK(rig.Update(1).Error() == ErrorCode::OutOfMemory);
    rig.scene.failRegionMip = -1;
    // 연결이 없는 동안의 갱신은 CPU 사슬만 바꾼다.
    rig.scene.Disconnect();
    rig.Texel(0, 5, 5) = 6;
    REQUIRE(rig.Update(1));
    rig.scene.Connect();
    REQUIRE(rig.texture->Acquire(rig.scene));
    CHECK(rig.scene.HasContentOf(*rig.texture));
    const usize from = rig.scene.callCount;
    REQUIRE(rig.Update(1));
    CHECK(rig.scene.callCount == from);
    rig.texture->Release(&rig.scene, rig.scene.ConnectionSerial());
}

// 두 영역의 사각형이 합쳐져 텍스처 폭 전체가 되면 사슬의 행을 그대로 올린다.
TEST(Terrain_RenderTextureUploadsFullRows) {
    TextureScene rig;
    REQUIRE(rig.ready);
    rig.Texel(0, 0, 2) = 3;
    rig.Texel(0, TextureRegionTexels - 1, 4) = 5;
    rig.scene.failRegionMip = 0;
    CHECK(rig.Update(0).Error() == ErrorCode::OutOfMemory);
    rig.scene.failRegionMip = -1;
    REQUIRE(rig.Update(1));
    CHECK(rig.scene.Count(SendCall::UpdateRegion) == 2);
    CHECK(rig.scene.uploadedTexels == static_cast<usize>(TextureRegionTexels) * 2 * 3);
    CHECK(rig.scene.HasContentOf(*rig.texture) && rig.scene.badRegions == 0);
    rig.texture->Release(&rig.scene, rig.scene.ConnectionSerial());
}

// 아무 데나 바꾸고 아무 mip이나 실패해도, 성공한 갱신 뒤에는 렌더 쪽이 CPU 사슬과 같다.
TEST(Terrain_RenderTextureRandomUpdatesMatch) {
    TextureScene rig;
    REQUIRE(rig.ready);
    uint32 random = 0x9e3779b9u;
    const auto next = [&](uint32 count) noexcept {
        random = random * 1664525u + 1013904223u;
        return static_cast<int32>((random >> 16) % count);
    };
    for (uint32 round = 0; round < TextureRounds; ++round) {
        const int32 changes = next(4);
        for (int32 change = 0; change < changes; ++change) {
            const int32 mip = next(TextureMips);
            const uint32 side = static_cast<uint32>(TextureRegionTexels >> mip);
            const int32 x = next(side);
            rig.Texel(mip, x, next(side)) = static_cast<uint8>(next(3));
        }

        // 절반쯤은 실패하지 않는다. 호출 기록은 채우지 않는다.
        rig.scene.failRegionMip = next(TextureMips * 2);
        rig.scene.callCount = 0;
        if (rig.Update(next(2))) {
            CHECK(rig.scene.HasContentOf(*rig.texture));
        }
    }

    rig.scene.failRegionMip = -1;
    REQUIRE(rig.Update(0));
    CHECK(rig.scene.HasContentOf(*rig.texture) && rig.scene.badRegions == 0);
    rig.texture->Release(&rig.scene, rig.scene.ConnectionSerial());
}

} // namespace rocks::test::terrain_render_texture_tests_file
