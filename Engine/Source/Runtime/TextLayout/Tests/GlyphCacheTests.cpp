#include "GlyphCacheTestFaces.h"

#include <Base/InitializerList.h>
#include <Core/Containers/ContainerDetail.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/FontAtlas.h>
#include <TextLayout/GlyphCache.h>
#include <TextLayout/TextBackend.h>
#include <string.h>

using namespace rocks;
namespace glyph_cache_tests_file {

// atlas 칸 할당과 글리프 cache 규칙 시험이다(Docs/Design/Font 6.6·6.8절 FT2d). backend 대신 가짜
// face가 정해진 크기의 비트맵을 내므로 FreeType 없이 UE 규칙(guillotine 분할 순서, 여백 보정,
// atlas 밖 텍스처, flush 계수)을 정확히 단언한다.

namespace {

using namespace glyph_cache_test;

// FakeFace의 글리프 번호는 한 변의 화소 수다. 0은 빈칸처럼 잉크가 없다.
constexpr uint32 BlankGlyph = 0;

// 가장 작은 atlas 한 변(설정은 이 값으로 잘린다)이다.
constexpr uint32 SmallAtlas = text::MinFontAtlasSize;

constexpr text::AtlasRect Rect(uint32 x, uint32 y, uint32 width, uint32 height) noexcept {
    return {x, y, width, height};
}

// 24 pt(32 px)·거리장 ppem 32 MSDF 키다. 외곽선 2는 바깥 spread를 2/32에서 4/32 em으로 넓히고
// 범주(floor(ln spread))는 같다.
constexpr uint32 FieldPpem = 32;
constexpr float WideOutline = 2.0f;

text::GlyphKey FieldKey(text::FontFaceId face, float outline) noexcept {
    return {.face = face,
            .glyphIndex = 7,
            .size = 24.0f,
            .scale = 1.0f,
            .outline = {.size = outline},
            .mode = text::FontRasterMode::Msdf,
            .distanceFieldPpem = FieldPpem};
}

// 풀지 못한 윤곽의 경고를 센다.
class OutlineWarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        const bool counted = event.level == LogLevel::Warning &&
                             event.messageTemplate.StartsWith("The outline of glyph ");
        count += counted ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 count = 0;
};

UniquePtr<text::GlyphCache> MakeCache(SystemAllocator& allocator, FakeFaces& faces) noexcept {
    auto cache = text::GlyphCache::TryCreate(
        allocator, *faces.cache, {.alphaAtlasSize = SmallAtlas, .colorAtlasSize = SmallAtlas});
    return cache ? Move(cache.Value()) : UniquePtr<text::GlyphCache>();
}

} // namespace

TEST(TextLayout_AtlasPageSplitsLikeUnreal) {
    SystemAllocator allocator;
    auto page = text::FontAtlasPage::TryCreate(allocator, SmallAtlas, SmallAtlas,
                                               text::FontAtlasContent::Alpha);
    CHECK(static_cast<bool>(page));
    if (!page) {
        return;
    }

    uint8 pixels[20 * 20];
    memset(pixels, FakeCoverage, sizeof(pixels));
    const Span<const uint8> tenByTen(pixels, 100);
    text::AtlasRect slot;
    // 10×10(여백 포함 12×12) 첫 칸은 원점이다. 남는 높이 116 ≤ 너비 116이라 세로로 나뉘어
    // 오른쪽 (12,0,116,128)과 아래 (0,12,12,116)가 남는다.
    auto first = page.Value()->Add(10, 10, tenByTen, slot);
    CHECK(first && first.Value() && slot == Rect(0, 0, 12, 12));
    // 같은 너비 구간(16)의 아래 조각이 먼저 쓰인다.
    auto second = page.Value()->Add(10, 10, tenByTen, slot);
    CHECK(second && second.Value() && slot == Rect(0, 12, 12, 12));
    auto third = page.Value()->Add(10, 10, tenByTen, slot);
    CHECK(third && third.Value() && slot == Rect(0, 24, 12, 12));
    // 22 너비는 구간 32부터 찾으므로 오른쪽 큰 조각에 간다.
    auto wide = page.Value()->Add(20, 20, Span<const uint8>(pixels, sizeof(pixels)), slot);
    CHECK(wide && wide.Value() && slot == Rect(12, 0, 22, 22));

    // 화소는 여백 1 px 안쪽에 복사되고 여백은 0이다.
    const Span<const uint8> atlas = page.Value()->Pixels();
    CHECK(atlas[0] == 0 && atlas[1] == 0 && atlas[SmallAtlas] == 0);
    CHECK(atlas[SmallAtlas + 1] == FakeCoverage);
    CHECK(atlas[10 * SmallAtlas + 10] == FakeCoverage && atlas[11 * SmallAtlas + 11] == 0);

    // 바뀐 사각형은 넣은 칸의 합이고, 가져가면 비워진다.
    text::AtlasRect dirty;
    CHECK(page.Value()->TakeDirtyRegion(dirty) && dirty == Rect(0, 0, 34, 36));
    CHECK(!page.Value()->TakeDirtyRegion(dirty));

    // 되돌린 사각형은 다시 나오고, 그 뒤에 바뀐 것과 합쳐진다. 빈 것과 페이지를 넘는 것은 무시한다.
    page.Value()->RestoreDirtyRegion(Rect(0, 0, 0, 4));
    page.Value()->RestoreDirtyRegion(Rect(SmallAtlas - 1, 0, 2, 1));
    CHECK(!page.Value()->TakeDirtyRegion(dirty));
    page.Value()->RestoreDirtyRegion(Rect(12, 0, 22, 22));
    CHECK(page.Value()->TakeDirtyRegion(dirty) && dirty == Rect(12, 0, 22, 22));
    page.Value()->RestoreDirtyRegion(dirty);
    REQUIRE(page.Value()->Replace(Rect(1, 25, 10, 10), tenByTen));
    CHECK(page.Value()->TakeDirtyRegion(dirty) && dirty == Rect(1, 0, 33, 35));
}

TEST(TextLayout_AtlasPageEdgeCases) {
    SystemAllocator allocator;
    CHECK(text::FontAtlasPage::TryCreate(allocator, 0, SmallAtlas, text::FontAtlasContent::Alpha)
              .Error() == ErrorCode::InvalidArgument);
    auto page = text::FontAtlasPage::TryCreate(allocator, SmallAtlas, SmallAtlas,
                                               text::FontAtlasContent::Color);
    if (!page) {
        CHECK(false);
        return;
    }

    text::AtlasRect slot;
    // 크기 0(공백)도 여백만 있는 칸을 받고 화소는 바뀌지 않는다.
    auto empty = page.Value()->Add(0, 0, {}, slot);
    CHECK(empty && empty.Value() && slot == Rect(0, 0, 2, 2));
    text::AtlasRect dirty;
    CHECK(!page.Value()->TakeDirtyRegion(dirty));
    // Color는 화소 4 byte다 — 수가 맞지 않으면 InvalidArgument다.
    uint8 one[4] = {1, 2, 3, 4};
    CHECK(page.Value()->Add(1, 1, Span<const uint8>(one, 3), slot).Error() ==
          ErrorCode::InvalidArgument);
    auto fitted = page.Value()->Add(1, 1, Span<const uint8>(one, 4), slot);
    CHECK(fitted && fitted.Value());
    // 여백을 더하면 페이지보다 큰 글리프는 자리가 없다.
    Array<uint8> big(allocator);
    CHECK(static_cast<bool>(big.TryResize(static_cast<usize>(SmallAtlas) * SmallAtlas * 4)));
    auto tooBig = page.Value()->Add(SmallAtlas, SmallAtlas, big.View(), slot);
    CHECK(tooBig && !tooBig.Value());

    // 꽉 차면 false다(126×126은 첫 페이지에 하나만 들어간다).
    auto fresh = text::FontAtlasPage::TryCreate(allocator, SmallAtlas, SmallAtlas,
                                                text::FontAtlasContent::Alpha);
    if (fresh) {
        Array<uint8> large(allocator);
        CHECK(static_cast<bool>(large.TryResize(126 * 126)));
        auto once = fresh.Value()->Add(126, 126, large.View(), slot);
        auto twice = fresh.Value()->Add(126, 126, large.View(), slot);
        CHECK(once && once.Value() && twice && !twice.Value());
    }
}

// 화소 byte 수를 직접 주는 페이지(UI 거리장 R16Float는 2)다.
TEST(TextLayout_AtlasPageExplicitBytesPerPixel) {
    SystemAllocator allocator;
    constexpr uint32 halfFloatBytes = 2;
    CHECK(text::FontAtlasPage::TryCreate(allocator, SmallAtlas, SmallAtlas, uint32{0}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(text::FontAtlasPage::TryCreate(allocator, SmallAtlas, SmallAtlas,
                                         text::MaxFontAtlasBytesPerPixel + 1)
              .Error() == ErrorCode::InvalidArgument);
    auto page = text::FontAtlasPage::TryCreate(allocator, SmallAtlas, SmallAtlas, halfFloatBytes);
    if (!page) {
        CHECK(false);
        return;
    }

    CHECK(page.Value()->BytesPerPixel() == halfFloatBytes);
    CHECK(page.Value()->Pixels().Size() == usize{SmallAtlas} * SmallAtlas * halfFloatBytes);
    // 2×1 화소 = 4 byte다. 3 byte는 InvalidArgument다.
    const uint8 pixels[4] = {11, 12, 13, 14};
    text::AtlasRect slot;
    CHECK(page.Value()->Add(2, 1, Span<const uint8>(pixels, 3), slot).Error() ==
          ErrorCode::InvalidArgument);
    auto added = page.Value()->Add(2, 1, Span<const uint8>(pixels, 4), slot);
    CHECK(added && added.Value());
    // 칸 안쪽(여백 1 다음)에 화소 byte가 그대로 들어간다.
    const usize row = usize{SmallAtlas} * halfFloatBytes;
    const usize start = (slot.y + text::FontAtlasPadding) * row +
                        (slot.x + text::FontAtlasPadding) * halfFloatBytes;
    const Span<const uint8> stored = page.Value()->Pixels();
    CHECK(stored[start] == 11 && stored[start + 1] == 12 && stored[start + 2] == 13 &&
          stored[start + 3] == 14);
}

// 잉크가 없는 글리프는 칸도 페이지도 얻지 않고, 한 번만 래스터한다.
TEST(TextLayout_GlyphCacheKeepsNoPixelsForBlankGlyphs) {
    SystemAllocator allocator;
    FakeFaces faces;
    REQUIRE(faces.Create(allocator));
    auto cache = MakeCache(allocator, faces);
    REQUIRE(cache);
    for (uint32 attempt = 0; attempt < 2; ++attempt) {
        const auto blank = cache->FindOrAdd(Key(faces.id, BlankGlyph));
        REQUIRE(blank);
        CHECK(blank.Value().valid && blank.Value().rect == text::AtlasRect{});
    }

    CHECK(cache->TextureCount() == 0 && faces.backend->rasterCount == 1);
}

TEST(TextLayout_GlyphCacheFindsAndRemembers) {
    SystemAllocator allocator;
    FakeFaces faces;
    REQUIRE(faces.Create(allocator));
    auto cache = MakeCache(allocator, faces);
    if (cache.Get() == nullptr) {
        CHECK(false);
        return;
    }

    auto glyph = cache->FindOrAdd(Key(faces.id, 10));
    CHECK(glyph && glyph.Value().valid);
    if (glyph) {
        // bearing은 여백만큼 보정한다(UE: x − 여백, y + 여백).
        CHECK(glyph.Value().rect == Rect(0, 0, 12, 12));
        CHECK(glyph.Value().bearingX == FakeBearingX - 1 &&
              glyph.Value().bearingY == FakeBearingY + 1);
        CHECK(glyph.Value().content == text::FontAtlasContent::Alpha && glyph.Value().texture == 0);
    }

    // 같은 키는 다시 래스터하지 않는다. 기울임·외곽선이 다르면 다른 키다.
    auto again = cache->FindOrAdd(Key(faces.id, 10));
    CHECK(again && again.Value().rect == Rect(0, 0, 12, 12) && faces.backend->rasterCount == 1);
    text::GlyphKey skewed = Key(faces.id, 10);
    skewed.skew = 0.2f;
    text::GlyphKey outlined = Key(faces.id, 10);
    outlined.outline.size = 1.0f;
    CHECK(cache->FindOrAdd(skewed) && cache->FindOrAdd(outlined) &&
          faces.backend->rasterCount == 3);

    // 래스터 실패는 invalid로 기억한다. 할당 실패는 기억하지 않고 오류다.
    auto failed = cache->FindOrAdd(Key(faces.id, FailingGlyph));
    CHECK(failed && !failed.Value().valid);
    CHECK(cache->FindOrAdd(Key(faces.id, FailingGlyph)) && faces.backend->rasterCount == 4);
    CHECK(cache->FindOrAdd(Key(faces.id, OutOfMemoryGlyph)).Error() == ErrorCode::OutOfMemory);
    CHECK(cache->FindOrAdd(Key(faces.id, OutOfMemoryGlyph)).Error() == ErrorCode::OutOfMemory);
    CHECK(faces.backend->rasterCount == 6);

    // 컬러는 따로 페이지를 쓴다.
    auto color = cache->FindOrAdd(Key(faces.id, ColorGlyphBase + 4));
    CHECK(color && color.Value().valid && color.Value().content == text::FontAtlasContent::Color);
    CHECK(color && color.Value().texture == 1);
    const text::GlyphCacheStats stats = cache->Stats();
    CHECK(stats.glyphs == 5 && stats.alphaPages == 1 && stats.colorPages == 1);
    CHECK(stats.textureBytes == SmallAtlas * SmallAtlas * 5);

    // 잘못된 키다.
    CHECK(cache->FindOrAdd({.size = 24.0f}).Error() == ErrorCode::InvalidArgument);
    CHECK(cache->FindOrAdd({.face = faces.id, .size = 0.0f}).Error() == ErrorCode::InvalidArgument);
    CHECK(cache->Texture(cache->TextureCount()).Error() == ErrorCode::InvalidArgument);
}

// 쓴 화소와 설정별 글리프 수다(ui.font.dump_cache_stats). 실패한 글리프는 세지 않고, 크기가 다르면
// 줄이 다르며, 외곽선이 다른 거리장은 한 줄이다.
TEST(TextLayout_GlyphCacheCountsItsContents) {
    constexpr float LargeSize = 48.0f;
    SystemAllocator allocator;
    FakeFaces faces;
    REQUIRE(faces.Create(allocator));
    faces.backend->geometry = true;
    auto cache = MakeCache(allocator, faces);
    REQUIRE(cache);
    Array<text::GlyphCacheUsage> usage(allocator);
    REQUIRE(cache->CollectUsage(usage));
    CHECK(usage.IsEmpty() && cache->Stats().texturePixels == 0 && cache->Stats().glyphPixels == 0);

    text::GlyphKey large = Key(faces.id, 10);
    large.size = LargeSize;
    REQUIRE(cache->FindOrAdd(large));
    REQUIRE(cache->FindOrAdd(Key(faces.id, 10)));
    REQUIRE(cache->FindOrAdd(Key(faces.id, 6)));
    REQUIRE(cache->FindOrAdd(Key(faces.id, FailingGlyph)));
    // 여백을 더한 칸 12x12 둘과 8x8 하나다.
    text::GlyphCacheStats stats = cache->Stats();
    CHECK(stats.glyphPixels == 2 * 12 * 12 + 8 * 8);
    CHECK(stats.texturePixels == SmallAtlas * SmallAtlas);

    auto field = cache->FindOrAdd(FieldKey(faces.id, 0));
    REQUIRE(field && field.Value().distanceField);
    REQUIRE(cache->FindOrAdd(FieldKey(faces.id, WideOutline * WideOutline * WideOutline)));
    stats = cache->Stats();
    CHECK(stats.texturePixels > SmallAtlas * SmallAtlas);

    REQUIRE(cache->CollectUsage(usage));
    REQUIRE(usage.Size() == 3);
    CHECK(!usage[0].distanceField && usage[0].size == 24.0f && usage[0].glyphs == 2);
    CHECK(!usage[1].distanceField && usage[1].size == LargeSize && usage[1].glyphs == 1);
    CHECK(usage[2].distanceField && usage[2].size == static_cast<float>(FieldPpem));
    CHECK(usage[2].glyphs == 2 && usage[2].face == faces.id);
}

TEST(TextLayout_GlyphCacheTexturesAndDirtyRegions) {
    SystemAllocator allocator;
    FakeFaces faces;
    REQUIRE(faces.Create(allocator));
    // atlas 크기는 128–2048로 잘린다.
    auto cache = text::GlyphCache::TryCreate(allocator, *faces.cache, {.alphaAtlasSize = 16});
    if (!cache) {
        CHECK(false);
        return;
    }

    CHECK(static_cast<bool>(cache.Value()->FindOrAdd(Key(faces.id, 10))));
    auto info = cache.Value()->Texture(0);
    CHECK(info && info.Value().atlas && info.Value().width == SmallAtlas);
    CHECK(info && info.Value().pixels.Size() == SmallAtlas * SmallAtlas);
    // 새 텍스처는 전체를 올리고, 그다음은 넣은 칸만이다.
    text::AtlasRect dirty;
    CHECK(cache.Value()->HasDirtyRegions());
    CHECK(cache.Value()->TakeDirtyRegion(0, dirty) && dirty == Rect(0, 0, SmallAtlas, SmallAtlas));
    CHECK(!cache.Value()->TakeDirtyRegion(0, dirty) && !cache.Value()->HasDirtyRegions());
    CHECK(static_cast<bool>(cache.Value()->FindOrAdd(Key(faces.id, 11))));
    CHECK(cache.Value()->HasDirtyRegions());
    // 13 너비는 아래 조각(너비 12)에 맞지 않아 오른쪽 조각에 간다.
    CHECK(cache.Value()->TakeDirtyRegion(0, dirty) && dirty == Rect(12, 0, 13, 13));
    CHECK(!cache.Value()->TakeDirtyRegion(7, dirty));
    cache.Value()->RestoreDirtyRegion(7, dirty);
    cache.Value()->RestoreDirtyRegion(0, Rect(12, 0, 13, 13));
    CHECK(cache.Value()->TakeDirtyRegion(0, dirty) && dirty == Rect(12, 0, 13, 13));

    // 한 변이 atlas보다 크면 atlas 밖 텍스처다(여백·bearing 보정 없음).
    auto big = cache.Value()->FindOrAdd(Key(faces.id, SmallAtlas + 1));
    CHECK(big && big.Value().valid && big.Value().texture == 1);
    CHECK(big && big.Value().rect == Rect(0, 0, SmallAtlas + 1, SmallAtlas + 1));
    CHECK(big && big.Value().bearingX == FakeBearingX && big.Value().bearingY == FakeBearingY);
    auto bigInfo = cache.Value()->Texture(1);
    CHECK(bigInfo && !bigInfo.Value().atlas && bigInfo.Value().width == SmallAtlas + 1);
    // atlas 밖 텍스처는 되돌리면 전체가 다시 나온다.
    CHECK(cache.Value()->TakeDirtyRegion(1, dirty) &&
          dirty == Rect(0, 0, SmallAtlas + 1, SmallAtlas + 1));
    CHECK(!cache.Value()->TakeDirtyRegion(1, dirty));
    cache.Value()->RestoreDirtyRegion(1, dirty);
    CHECK(cache.Value()->TakeDirtyRegion(1, dirty) &&
          dirty == Rect(0, 0, SmallAtlas + 1, SmallAtlas + 1));
    CHECK(cache.Value()->Stats().nonAtlasTextures == 1);
    // 한 변이 atlas와 같으면 여백 때문에 새 페이지에도 들어가지 않는다(UE와 같이 invalid).
    auto edge = cache.Value()->FindOrAdd(Key(faces.id, SmallAtlas));
    CHECK(edge && !edge.Value().valid && cache.Value()->Stats().alphaPages == 2);
}

TEST(TextLayout_GlyphCacheFlushCountersMatchUnreal) {
    SystemAllocator allocator;
    FakeFaces faces;
    REQUIRE(faces.Create(allocator));
    auto cache = MakeCache(allocator, faces);
    if (cache.Get() == nullptr) {
        CHECK(false);
        return;
    }

    // 100×100은 128 페이지에 하나씩만 들어간다. 프레임 0에 두 번째 페이지가 생기면 마지막 요청
    // (생성 때 = 프레임 0)에서 성장 창(1) 안이라 한도를 2로 올리고 비우지 않는다.
    CHECK(static_cast<bool>(cache->FindOrAdd(Key(faces.id, 100))));
    CHECK(static_cast<bool>(cache->FindOrAdd(Key(faces.id, 101))));
    CHECK(cache->Stats().alphaPages == 2 && !cache->AdvanceFrame());
    CHECK(!cache->AdvanceFrame() && !cache->AdvanceFrame());
    // 프레임 3에 세 번째 페이지는 창 밖이라 flush를 요청한다. 그 프레임 안에서는 글리프가 남는다.
    auto third = cache->FindOrAdd(Key(faces.id, 102));
    CHECK(third && third.Value().valid && cache->Stats().alphaPages == 3);
    CHECK(cache->AdvanceFrame());
    CHECK(cache->Stats().glyphs == 0 && cache->TextureCount() == 0);

    // 요청(프레임 3) 직후 창 안(프레임 4)에서 다시 늘면 한도를 올리고 비우지 않는다.
    CHECK(static_cast<bool>(cache->FindOrAdd(Key(faces.id, 100))));
    CHECK(static_cast<bool>(cache->FindOrAdd(Key(faces.id, 101))));
    CHECK(!cache->AdvanceFrame());

    // 명시 요청은 다음 프레임 경계에서 비운다.
    cache->RequestFlush();
    CHECK(cache->Stats().glyphs == 2);
    CHECK(cache->AdvanceFrame() && cache->Stats().glyphs == 0 && !cache->AdvanceFrame());
}

TEST(TextLayout_GlyphCacheTextureLimit) {
    SystemAllocator allocator;
    FakeFaces faces;
    REQUIRE(faces.Create(allocator));
    auto cache = MakeCache(allocator, faces);
    if (cache.Get() == nullptr) {
        CHECK(false);
        return;
    }

    // atlas 밖 텍스처 255개(UE uint8 번호)까지 받고 그다음은 invalid다.
    for (uint32 index = 0; index < text::MaxFontTextures; ++index) {
        auto glyph = cache->FindOrAdd(Key(faces.id, SmallAtlas + 1 + index % 2 + 2 * (index / 2)));
        CHECK(glyph && glyph.Value().valid);
    }

    CHECK(cache->TextureCount() == text::MaxFontTextures);
    auto over = cache->FindOrAdd(Key(faces.id, SmallAtlas + 1000));
    CHECK(over && !over.Value().valid && cache->TextureCount() == text::MaxFontTextures);
}

// 같은 범주의 거리장을 넓히다 텍스처 상한에 걸리면 있던 거리장을 두고 이번 요청만 invalid다(UE
// FontCache 1570–1574행, Docs/Design/UiToolkit 49.2절 UO1b2 리뷰 반영). 실패는 항목에 적어 flush
// 전에는 다시 만들지 않고(UO1b3 리뷰 L1), flush 뒤에는 다시 만든다.
TEST(TextLayout_GlyphCacheWideningAtTheTextureLimitKeepsTheField) {
    SystemAllocator allocator;
    FakeFaces faces;
    REQUIRE(faces.Create(allocator));
    FakeFieldBackend& backend = *faces.backend;
    backend.geometry = true;
    // atlas보다 큰 거리장이라 만들 때마다 텍스처 하나를 쓴다.
    backend.side = SmallAtlas + 1;
    auto created = text::GlyphCache::TryCreate(allocator, *faces.cache,
                                               {.alphaAtlasSize = SmallAtlas,
                                                .colorAtlasSize = SmallAtlas,
                                                .distanceFieldAtlasSize = SmallAtlas});
    REQUIRE(created);
    text::GlyphCache& cache = *created.Value();

    auto narrow = cache.FindOrAdd(FieldKey(faces.id, 0));
    REQUIRE(narrow);
    REQUIRE(narrow.Value().valid && narrow.Value().distanceField);
    for (uint32 index = 0; cache.TextureCount() < text::MaxFontTextures; ++index) {
        auto filler = cache.FindOrAdd(Key(faces.id, SmallAtlas + 1 + index));
        REQUIRE(filler && filler.Value().valid);
    }

    auto wide = cache.FindOrAdd(FieldKey(faces.id, WideOutline));
    REQUIRE(wide);
    CHECK(!wide.Value().valid);
    const uint32 callsAfterFailure = backend.calls;
    auto again = cache.FindOrAdd(FieldKey(faces.id, 0));
    REQUIRE(again);
    CHECK(again.Value().valid && again.Value().distanceField);
    CHECK(again.Value().texture == narrow.Value().texture);
    CHECK((again.Value().rect == narrow.Value().rect));
    CHECK(again.Value().emOuterSpread == narrow.Value().emOuterSpread);

    auto retried = cache.FindOrAdd(FieldKey(faces.id, WideOutline));
    REQUIRE(retried);
    CHECK(!retried.Value().valid);
    CHECK(backend.calls == callsAfterFailure);
    CHECK(cache.TextureCount() == text::MaxFontTextures);

    cache.RequestFlush();
    CHECK(cache.AdvanceFrame());
    auto fresh = cache.FindOrAdd(FieldKey(faces.id, WideOutline));
    REQUIRE(fresh);
    CHECK(fresh.Value().valid && fresh.Value().distanceField);
    CHECK(backend.calls > callsAfterFailure);
}

// 넓은 거리장만 만들 수 없으면 그 요청은 비트맵이고 좁은 거리장은 그대로 쓴다.
TEST(TextLayout_GlyphCacheWideningFailureKeepsTheField) {
    constexpr float NarrowOuterLimit = 0.1f;
    SystemAllocator allocator;
    FakeFaces faces;
    REQUIRE(faces.Create(allocator));
    FakeFieldBackend& backend = *faces.backend;
    backend.geometry = true;
    backend.failWiderThan = NarrowOuterLimit;
    auto created = text::GlyphCache::TryCreate(allocator, *faces.cache, {});
    REQUIRE(created);
    text::GlyphCache& cache = *created.Value();

    auto narrow = cache.FindOrAdd(FieldKey(faces.id, 0));
    REQUIRE(narrow);
    REQUIRE(narrow.Value().valid && narrow.Value().distanceField);
    auto wide = cache.FindOrAdd(FieldKey(faces.id, WideOutline));
    REQUIRE(wide);
    CHECK(wide.Value().valid && !wide.Value().distanceField);
    const uint32 callsAfterFailure = backend.calls;
    auto again = cache.FindOrAdd(FieldKey(faces.id, 0));
    REQUIRE(again);
    CHECK(again.Value().valid && again.Value().distanceField);
    CHECK((again.Value().rect == narrow.Value().rect));

    // 실패를 적었으므로 다시 넓히지 않고 비트맵을 준다.
    auto retried = cache.FindOrAdd(FieldKey(faces.id, WideOutline));
    REQUIRE(retried);
    CHECK(retried.Value().valid && !retried.Value().distanceField);
    CHECK((retried.Value().rect == wide.Value().rect));
    CHECK(backend.calls == callsAfterFailure);
}

// 겹친 윤곽은 글리프마다 한 번만 뽑아 풀고, 자리표시와 최종 거리장이 푼 윤곽을 함께
// 쓴다(Docs/Design/ Font 14.8절). 풀지 못하면 원본을 쓰고 수를 센다.
TEST(TextLayout_GlyphCacheResolvesOutlinesOnce) {
    SystemAllocator allocator;
    for (const bool oversized : {false, true}) {
        FakeFaces faces;
        REQUIRE(faces.Create(allocator));
        FakeFieldBackend& backend = *faces.backend;
        backend.geometry = true;
        backend.oversized = oversized;
        OutlineWarningCounter warnings;
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        LogSystem logs(allocator, config);
        REQUIRE(logs.Start());
        REQUIRE(logs.AddSink(warnings));
        const LogInstallScope installed(logs);
        auto created = text::GlyphCache::TryCreate(allocator, *faces.cache, {});
        REQUIRE(created);
        text::GlyphCache& cache = *created.Value();
        const usize contours = oversized ? 2 : 1;

        auto placeholder = cache.FindOrAdd(FieldKey(faces.id, 0));
        REQUIRE(placeholder && placeholder.Value().distanceField);
        CHECK(backend.contourCount == contours);
        auto wide = cache.FindOrAdd(FieldKey(faces.id, WideOutline * WideOutline * WideOutline));
        CHECK(wide && wide.Value().distanceField);
        auto made = cache.RunPendingDistanceFields(4);
        CHECK(made && made.Value() == 2 && backend.contourCount == contours);
        CHECK(backend.extractCount == 1);
        CHECK(cache.Stats().unresolvedOutlines == (oversized ? 1u : 0u));
        CHECK(logs.Flush());
        CHECK(warnings.count == (oversized ? 1u : 0u));

        // 다음 글리프부터는 세기만 한다.
        text::GlyphKey other = FieldKey(faces.id, 0);
        ++other.glyphIndex;
        CHECK(cache.FindOrAdd(other));
        CHECK(cache.Stats().unresolvedOutlines == (oversized ? 2u : 0u));
        CHECK(logs.Flush());
        CHECK(warnings.count == (oversized ? 1u : 0u));
    }
}

// 푸는 중의 메모리 부족은 기억하지 않는다. 다음 요청이 푼 윤곽으로 만든다.
TEST(TextLayout_GlyphCacheRetriesResolvingAfterOutOfMemory) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    FakeFaces faces;
    REQUIRE(faces.Create(allocator));
    FakeFieldBackend& backend = *faces.backend;
    backend.geometry = true;
    auto created = text::GlyphCache::TryCreate(allocator, *faces.cache, {});
    REQUIRE(created);
    text::GlyphCache& cache = *created.Value();
    int32 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 500; ++attempt) {
        allocator.FailOnAttempt(attempt);
        auto made = cache.FindOrAdd(FieldKey(faces.id, 0));
        allocator.DisableFailure();
        if (made) {
            CHECK(made.Value().valid && made.Value().distanceField);
            finished = true;
        } else {
            CHECK(made.Error() == ErrorCode::OutOfMemory);
            ++failures;
        }
    }

    CHECK(finished && failures > 10);
    CHECK(backend.contourCount == 1 && cache.Stats().unresolvedOutlines == 0);
}

// 생성(GenerateDistanceFields)은 페이지를 건드리지 않고 반영 대기로 두며, 반영
// (CommitDistanceFields)이 칸을 쓰고 pending을 푼다. flush는 반영 대기를 버린다(Docs/Design/
// UiToolkit 49.2절 UO1b4).
TEST(TextLayout_GlyphCacheGeneratesThenCommitsDistanceFields) {
    constexpr uint32 Budget = 8;
    SystemAllocator allocator;
    FakeFaces faces;
    REQUIRE(faces.Create(allocator));
    FakeFieldBackend& backend = *faces.backend;
    backend.geometry = true;
    auto created = text::GlyphCache::TryCreate(allocator, *faces.cache, {});
    REQUIRE(created);
    text::GlyphCache& cache = *created.Value();

    auto placeholder = cache.FindOrAdd(FieldKey(faces.id, 0));
    REQUIRE(placeholder);
    REQUIRE(placeholder.Value().valid && placeholder.Value().pending);
    CHECK(cache.PendingDistanceFieldCount() == 1);
    text::AtlasRect dirty;
    CHECK(cache.TakeDirtyRegion(placeholder.Value().texture, dirty));
    // 자리표시의 칸만 기다린다.
    const text::AtlasRect cell = placeholder.Value().rect;
    const text::AtlasRect beside = {cell.x + cell.width, cell.y, 1, cell.height};
    const auto pending = [&](const text::AtlasRect& region) noexcept {
        return cache.IsPending(placeholder.Value().texture, region);
    };
    CHECK(pending(cell) && !pending(beside));
    CHECK(!cache.IsPending(cache.TextureCount(), cell));

    auto made = cache.GenerateDistanceFields(Budget);
    REQUIRE(made);
    CHECK(made.Value() == 1);
    CHECK(pending(cell) && !pending(beside));
    CHECK(cache.PendingDistanceFieldCount() == 1);
    CHECK(!cache.TakeDirtyRegion(placeholder.Value().texture, dirty));
    auto stillPending = cache.FindOrAdd(FieldKey(faces.id, 0));
    REQUIRE(stillPending);
    CHECK(stillPending.Value().pending);

    CHECK(cache.CommitDistanceFields() == 1);
    CHECK(cache.PendingDistanceFieldCount() == 0);
    // 가져가기 전에는 아직 쓸 수 없다.
    CHECK(pending(cell));
    CHECK(cache.TakeDirtyRegion(placeholder.Value().texture, dirty));
    CHECK(!pending(cell));
    auto replaced = cache.FindOrAdd(FieldKey(faces.id, 0));
    REQUIRE(replaced);
    CHECK(!replaced.Value().pending);
    CHECK((replaced.Value().rect == placeholder.Value().rect));
    CHECK(cache.CommitDistanceFields() == 0);

    // flush 전에 만든 결과는 버린다.
    auto other = cache.FindOrAdd(FieldKey(faces.id, WideOutline * WideOutline * WideOutline));
    REQUIRE(other && other.Value().pending);
    auto otherMade = cache.GenerateDistanceFields(Budget);
    REQUIRE(otherMade);
    CHECK(otherMade.Value() == 1);
    cache.RequestFlush();
    CHECK(cache.AdvanceFrame());
    CHECK(cache.PendingDistanceFieldCount() == 0);
    CHECK(cache.CommitDistanceFields() == 0);
}

namespace {

// 생성 hook 장면의 cache·allocator·face 번호다.
struct AbandonScene {
    text::GlyphCache* cache = nullptr;
    test::NFailAllocator* allocator = nullptr;
    text::FontFaceId face{};
};

// 대기 목록 첫 용량(Array 첫 할당 — ContainerDetail.h GrowthCapacityWithin)이다.
constexpr uint32 FirstJobCapacity = 4;
// 대기 목록이 Array의 첫 할당 용량을 따른다는 가정을 고정한다(정책이 바뀌면 시험을 고친다).
constexpr usize FirstJobCapacityProbeLimit = 1024;
static_assert(rocks::detail::GrowthCapacityWithin(0, 1, FirstJobCapacityProbeLimit) ==
                  FirstJobCapacity,
              "The abandon test assumes the first Array allocation holds four jobs");
// 장면 글리프 번호의 시작이다(거리장 키마다 다른 글리프).
constexpr uint32 AbandonGlyphBase = 20;

text::GlyphKey FieldKeyFor(text::FontFaceId face, uint32 glyph) noexcept {
    text::GlyphKey key = FieldKey(face, 0);
    key.glyphIndex = glyph;
    return key;
}

} // namespace

// 생성이 잠금 밖에 있는 동안 소유 스레드가 넣은 작업이 대기 목록 용량을 채우고 그 생성이 메모리
// 부족이면, 작업을 되돌리지 못해 그 항목의 pending을 풀고 자리표시를 둔다(Docs/Design/UiToolkit
// 49.2절 — 리뷰 L3, 415b89bdb 리뷰 L1).
TEST(TextLayout_GlyphCacheAbandonsAJobItCannotRequeue) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    FakeFaces faces;
    REQUIRE(faces.Create(allocator));
    FakeFieldBackend& backend = *faces.backend;
    backend.geometry = true;
    auto created = text::GlyphCache::TryCreate(allocator, *faces.cache, {});
    REQUIRE(created);
    text::GlyphCache& cache = *created.Value();

    // 작업 넷으로 대기 목록을 첫 용량까지 채운다.
    for (uint32 index = 0; index < FirstJobCapacity; ++index) {
        auto queued = cache.FindOrAdd(FieldKeyFor(faces.id, AbandonGlyphBase + index));
        REQUIRE(queued && queued.Value().pending);
    }

    REQUIRE(cache.PendingDistanceFieldCount() == FirstJobCapacity);
    AbandonScene scene{&cache, &allocator, faces.id};
    backend.context = &scene;
    // 첫 작업을 꺼낸 뒤(남은 용량 1) 새 작업이 그 자리를 채우고, 이후 할당은 모두 실패한다.
    backend.generating = [](void* context) noexcept {
        auto& active = *static_cast<AbandonScene*>(context);
        auto added =
            active.cache->FindOrAdd(FieldKeyFor(active.face, AbandonGlyphBase + FirstJobCapacity));
        CHECK(added && added.Value().pending);
        // 셈을 0으로 되돌리고 다음 할당부터 실패시킨다.
        active.allocator->FailFromAttempt(1);
    };

    auto made = cache.GenerateDistanceFields(1);
    allocator.DisableFailure();
    CHECK(!made && made.Error() == ErrorCode::OutOfMemory);
    CHECK(cache.GeneratedDistanceFieldCount() == 0);
    // 버린 작업은 세지 않고, 넣은 작업과 남은 작업은 그대로다.
    CHECK(cache.PendingDistanceFieldCount() == FirstJobCapacity);
    auto abandoned = cache.FindOrAdd(FieldKeyFor(faces.id, AbandonGlyphBase));
    REQUIRE(abandoned);
    CHECK(abandoned.Value().valid && !abandoned.Value().pending);
    auto waiting = cache.FindOrAdd(FieldKeyFor(faces.id, AbandonGlyphBase + 1));
    REQUIRE(waiting);
    CHECK(waiting.Value().pending);

    // 남은 작업은 다음 생성이 만든다.
    auto rest = cache.GenerateDistanceFields(FirstJobCapacity * 2);
    REQUIRE(rest);
    CHECK(rest.Value() == FirstJobCapacity);
    CHECK(cache.GeneratedDistanceFieldCount() == FirstJobCapacity);
    CHECK(cache.CommitDistanceFields() == FirstJobCapacity);
    CHECK(cache.PendingDistanceFieldCount() == 0);
}

} // namespace glyph_cache_tests_file
