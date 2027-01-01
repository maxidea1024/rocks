#include "../../TextLayout/Tests/GlyphCacheTestFaces.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/GlyphCache.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiRender/GlyphCacheTextures.h>

// 글리프 cache 텍스처 업로드 시험이다(Docs/Design/UiToolkit 49.7절 UO4). 글리프를 더하면 그 칸만
// 올리는지, 실패한 칸을 다음에 다시 올리는지, atlas 밖 텍스처와 비운 뒤를 단언한다.

namespace rocks::ui {
namespace glyph_cache_textures_tests_file {

namespace {

using namespace glyph_cache_test;

constexpr uint32 AtlasSize = text::MinFontAtlasSize;

struct UploadBench {
    SystemAllocator allocator;
    NullUiRenderer renderer{allocator};
    FakeFaces faces;
    UniquePtr<text::GlyphCache> cache;

    bool Start() noexcept {
        if (!faces.Create(allocator)) {
            return false;
        }

        auto made = text::GlyphCache::TryCreate(
            allocator, *faces.cache, {.alphaAtlasSize = AtlasSize, .colorAtlasSize = AtlasSize});
        if (!made) {
            return false;
        }

        cache = Move(made.Value());
        return true;
    }

    bool Add(uint32 glyph) noexcept {
        auto added = cache->FindOrAdd(Key(faces.id, glyph));
        return added && added.Value().valid;
    }

    const NullUiRenderer::Stats& Stats() const noexcept {
        return renderer.Statistics();
    }
};

} // namespace

// 첫 업로드는 현재 화소로 텍스처를 만들고, 그 뒤에는 더한 글리프의 칸만 올린다.
TEST(UiRender_GlyphCacheTexturesUploadOnlyTheChangedRegion) {
    UploadBench bench;
    REQUIRE(bench.Start());
    GlyphCacheTextures textures(bench.allocator, bench.renderer);
    REQUIRE(bench.Add(10));
    REQUIRE(textures.Upload(*bench.cache));
    CHECK(!textures.Resource(0).IsNull() && textures.Resource(1).IsNull());
    CHECK(bench.Stats().textureUpdates == 0);

    // 바뀐 것이 없으면 올리지 않는다.
    REQUIRE(textures.Upload(*bench.cache));
    CHECK(bench.Stats().textureUpdates == 0);

    // 11 화소 글리프는 여백을 더한 13×13 칸이다(위치는 TextLayout 시험과 같은 분할 규칙).
    REQUIRE(bench.Add(11));
    REQUIRE(textures.Upload(*bench.cache));
    CHECK(bench.Stats().textureUpdates == 1 && bench.Stats().textureRegionUpdates == 1);
    CHECK((bench.renderer.LastTextureRegion() == UiTextureRegion{12, 0, 13, 13}));
    // 회색조라 화소마다 1 byte다.
    CHECK(bench.Stats().textureUpdateBytes == 13 * 13);

    // 컬러 글리프는 다른 텍스처이고 화소마다 4 byte다.
    REQUIRE(bench.Add(ColorGlyphBase + 8));
    REQUIRE(textures.Upload(*bench.cache));
    CHECK(!textures.Resource(1).IsNull() && bench.Stats().textureUpdates == 1);
    REQUIRE(bench.Add(ColorGlyphBase + 6));
    REQUIRE(textures.Upload(*bench.cache));
    CHECK(bench.Stats().textureRegionUpdates == 2);
    CHECK(bench.Stats().textureUpdateBytes == 13 * 13 + 8 * 8 * 4);
}

// 올리지 못한 칸은 잃지 않는다: 그 사이에 더한 글리프와 합쳐 다음에 올린다.
TEST(UiRender_GlyphCacheTexturesRetryAFailedRegion) {
    UploadBench bench;
    REQUIRE(bench.Start());
    GlyphCacheTextures textures(bench.allocator, bench.renderer);
    REQUIRE(bench.Add(10));
    REQUIRE(textures.Upload(*bench.cache));

    REQUIRE(bench.Add(11));
    bench.renderer.FailNextTextureUpdate(ErrorCode::OutOfMemory);
    CHECK(textures.Upload(*bench.cache).Error() == ErrorCode::OutOfMemory);
    CHECK(bench.Stats().textureUpdates == 0);

    REQUIRE(textures.Upload(*bench.cache));
    CHECK(bench.Stats().textureRegionUpdates == 1);
    CHECK((bench.renderer.LastTextureRegion() == UiTextureRegion{12, 0, 13, 13}));

    // 실패한 뒤 글리프를 더하면 두 칸을 덮는 사각형 하나다.
    REQUIRE(bench.Add(9));
    text::AtlasRect lost;
    REQUIRE(bench.cache->TakeDirtyRegion(0, lost));
    bench.cache->RestoreDirtyRegion(0, lost);
    bench.renderer.FailNextTextureUpdate(ErrorCode::OutOfMemory);
    CHECK(!textures.Upload(*bench.cache));
    REQUIRE(bench.Add(8));
    REQUIRE(textures.Upload(*bench.cache));
    const UiTextureRegion both = bench.renderer.LastTextureRegion();
    CHECK(both.x <= lost.x && both.y <= lost.y);
    CHECK(both.x + both.width >= lost.x + lost.width);
    CHECK(both.y + both.height >= lost.y + lost.height);
    CHECK(both != (UiTextureRegion{lost.x, lost.y, lost.width, lost.height}));
}

// 비운 뒤에는 텍스처를 모두 놓고, 다음 업로드가 현재 화소로 다시 만든다.
TEST(UiRender_GlyphCacheTexturesRecreateAfterReset) {
    UploadBench bench;
    REQUIRE(bench.Start());
    GlyphCacheTextures textures(bench.allocator, bench.renderer);
    REQUIRE(bench.Add(10));
    // atlas보다 큰 글리프는 단독 텍스처다.
    REQUIRE(bench.Add(AtlasSize + 1));
    REQUIRE(textures.Upload(*bench.cache));
    CHECK(bench.renderer.LiveTextures() == 2);

    bench.cache->RequestFlush();
    REQUIRE(bench.cache->AdvanceFrame());
    textures.Reset();
    CHECK(bench.renderer.LiveTextures() == 0 && textures.Resource(0).IsNull());

    REQUIRE(bench.Add(10));
    REQUIRE(textures.Upload(*bench.cache));
    CHECK(bench.renderer.LiveTextures() == 1 && bench.Stats().textureUpdates == 0);
}

} // namespace glyph_cache_textures_tests_file
} // namespace rocks::ui
