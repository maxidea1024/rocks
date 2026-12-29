#include "TextLibrariesTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/FontFaceCache.h>
#include <TextLayout/GlyphCache.h>
#include <TextLayout/GlyphGeometryResolve.h>
#include <TextLayoutBackend/TextLayoutBackend.h>

using namespace rocks;
namespace distance_field_tests_file {

// 전처리 geometry·거리장 시험이다(Docs/Design/Font 6.5·6.8절 FT2e — UE SlateSdfGenerator 규칙).
// 거리 값은 플랫폼마다 다를 수 있어 구조(크기·채널·안팎 부호·결정성·자리표시 교체)를 단언한다.

namespace {

constexpr const char* RobotoPath = "Engine/Source/ThirdParty/TestFontRoboto/"
                                   "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";
constexpr const char* EmojiPath =
    "Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/NotoColorEmoji-U1F600.ttf";

constexpr float TestSize = 24.0f;
constexpr uint32 TestPpem = 32;
// 32 px 목표·ppem 32의 안쪽·바깥 spread(2 화소 = 1/16 em)다.
constexpr float TestSpread = 2.0f / 32.0f;
constexpr uint32 RobotoUnitsPerEm = 2048;
constexpr uint8 DistanceMidpoint = 128;
constexpr usize MtsdfChannels = 4;
constexpr usize TrueDistanceChannel = 3;

struct Fixture {
    SystemAllocator allocator;
    UniquePtr<text::FontFaceCache> faces;
    // faces가 소유한다.
    text::TextBackend* backend = nullptr;
    text::BackendFace* face = nullptr;
    text::FontFaceId id{};

    ~Fixture() noexcept {
        if (!id.IsNull()) {
            faces->Release(id);
        }
    }

    bool Open(const char* path) noexcept {
        if (!textlayouttest::EnsureTextLibraries()) {
            return false;
        }

        auto created = text::CreateTextBackend({.allocator = &allocator});
        if (!created) {
            return false;
        }

        auto made = text::FontFaceCache::TryCreate(allocator, Move(created.Value()));
        if (!made) {
            return false;
        }

        faces = Move(made.Value());
        backend = &faces->Backend();
        Array<uint8> bytes(allocator);
        if (!textlayouttest::ReadTestFile(path, bytes)) {
            return false;
        }

        auto data =
            text::FontFaceData::TryCreate(allocator, Span<const uint8>(bytes.Data(), bytes.Size()));
        if (!data) {
            return false;
        }

        auto acquired = faces->Acquire({.data = Move(data.Value())});
        if (!acquired) {
            return false;
        }

        id = acquired.Value();
        auto opened = faces->Open(id);
        if (!opened) {
            return false;
        }

        face = opened.Value();
        return true;
    }

    text::DistanceFieldRequest Request(bool multichannel, bool approximate = false) const noexcept {
        return {.multichannel = multichannel,
                .approximate = approximate,
                .ppem = TestPpem,
                .emOuterSpread = TestSpread,
                .emInnerSpread = TestSpread};
    }
};

// 화소 (x, y)의 거리 값(MTSDF는 실제 거리 채널)이다.
uint8 DistanceAt(const text::GlyphBitmap& bitmap, int32 x, int32 y) noexcept {
    const usize channels =
        bitmap.content == text::FontAtlasContent::DistanceField ? MtsdfChannels : 1;
    const usize channel = channels == MtsdfChannels ? TrueDistanceChannel : 0;
    return bitmap.pixels[(static_cast<usize>(y) * bitmap.width + x) * channels + channel];
}

} // namespace

TEST(TextLayoutBackend_ExtractsGlyphGeometry) {
    Fixture fixture;
    CHECK(fixture.Open(RobotoPath));
    if (fixture.face == nullptr) {
        return;
    }

    text::GlyphGeometry geometry(fixture.allocator);
    CHECK(static_cast<bool>(
        fixture.face->ExtractGeometry(fixture.face->GlyphIndex('O').Value(), geometry)));
    // 'O'는 바깥·안쪽 윤곽 둘이고 TrueType이라 2차 곡선이 있다.
    CHECK(geometry.unitsPerEm == RobotoUnitsPerEm && geometry.contourEdgeEnds.Size() == 2);
    bool quadratic = false;
    usize points = 0;
    for (const text::GeometryEdgeKind kind : geometry.edgeKinds) {
        quadratic = quadratic || kind == text::GeometryEdgeKind::Quadratic;
        points += static_cast<usize>(kind) + 1;
    }

    CHECK(quadratic && points == geometry.points.Size());

    // 같은 geometry는 늘 같은 거리장이다.
    text::GlyphBitmap first(fixture.allocator);
    text::GlyphBitmap second(fixture.allocator);
    CHECK(static_cast<bool>(
        fixture.backend->GenerateDistanceField(geometry, fixture.Request(true), first)));
    CHECK(static_cast<bool>(
        fixture.backend->GenerateDistanceField(geometry, fixture.Request(true), second)));
    bool same = first.pixels.Size() == second.pixels.Size() && first.pixels.Size() > 0;
    for (usize index = 0; same && index < first.pixels.Size(); ++index) {
        same = first.pixels[index] == second.pixels[index];
    }

    CHECK(same);

    // 공백(윤곽 없음)·비트맵 글꼴은 Unsupported, 범위 밖 글리프는 InvalidArgument다.
    CHECK(fixture.face->ExtractGeometry(fixture.face->GlyphIndex(' ').Value(), geometry).Error() ==
          ErrorCode::Unsupported);
    CHECK(fixture.face->ExtractGeometry(1u << 20, geometry).Error() == ErrorCode::InvalidArgument);
    Fixture emoji;
    CHECK(emoji.Open(EmojiPath));
    if (emoji.face != nullptr) {
        CHECK(emoji.face->ExtractGeometry(emoji.face->GlyphIndex(0x1F600).Value(), geometry)
                  .Error() == ErrorCode::Unsupported);
    }
}

TEST(TextLayoutBackend_GeneratesDistanceFields) {
    Fixture fixture;
    CHECK(fixture.Open(RobotoPath));
    if (fixture.face == nullptr) {
        return;
    }

    text::GlyphGeometry geometry(fixture.allocator);
    CHECK(static_cast<bool>(
        fixture.face->ExtractGeometry(fixture.face->GlyphIndex('I').Value(), geometry)));

    text::GlyphBitmap mtsdf(fixture.allocator);
    text::GlyphBitmap sdf(fixture.allocator);
    text::GlyphBitmap approximate(fixture.allocator);
    CHECK(static_cast<bool>(
        fixture.backend->GenerateDistanceField(geometry, fixture.Request(true), mtsdf)));
    CHECK(static_cast<bool>(
        fixture.backend->GenerateDistanceField(geometry, fixture.Request(false), sdf)));
    CHECK(static_cast<bool>(fixture.backend->GenerateDistanceField(
        geometry, fixture.Request(true, true), approximate)));

    CHECK(mtsdf.content == text::FontAtlasContent::DistanceField &&
          sdf.content == text::FontAtlasContent::Alpha);
    CHECK(mtsdf.pixels.Size() == static_cast<usize>(mtsdf.width) * mtsdf.height * MtsdfChannels);
    CHECK(sdf.pixels.Size() == static_cast<usize>(sdf.width) * sdf.height);
    // 자리표시와 최종 결과는 크기·bearing이 같다(같은 칸을 덮어쓴다).
    CHECK(approximate.width == mtsdf.width && approximate.height == mtsdf.height);
    CHECK(sdf.width == mtsdf.width && sdf.bearingX == mtsdf.bearingX &&
          sdf.bearingY == mtsdf.bearingY);
    // 'I'는 32 px에서 약 23 px 높이·3 px 너비이고 spread 2 px + 반 화소씩 더해진다.
    CHECK(mtsdf.height >= 26 && mtsdf.height <= 32 && mtsdf.width >= 6 && mtsdf.width <= 12);
    CHECK(mtsdf.bearingY > 20 && mtsdf.bearingX <= 2);

    // 가운데는 안(> 128), 모서리는 밖(< 128)이다. 첫 행이 위다.
    for (const text::GlyphBitmap* bitmap : {&mtsdf, &sdf, &approximate}) {
        CHECK(DistanceAt(*bitmap, bitmap->width / 2, bitmap->height / 2) > DistanceMidpoint);
        CHECK(DistanceAt(*bitmap, 0, 0) < DistanceMidpoint);
        CHECK(DistanceAt(*bitmap, bitmap->width - 1, bitmap->height - 1) < DistanceMidpoint);
    }

    // 자리표시는 한 값을 네 채널에 쓴다(UE MakePlaceholder).
    const usize center =
        (static_cast<usize>(approximate.height / 2) * approximate.width + approximate.width / 2) *
        MtsdfChannels;
    CHECK(approximate.pixels[center] == approximate.pixels[center + 3]);

    // 잘못된 요청이다.
    text::DistanceFieldRequest bad = fixture.Request(true);
    bad.ppem = 0;
    CHECK(fixture.backend->GenerateDistanceField(geometry, bad, mtsdf).Error() ==
          ErrorCode::InvalidArgument);
    bad = fixture.Request(true);
    bad.emInnerSpread = 0.0f;
    CHECK(fixture.backend->GenerateDistanceField(geometry, bad, mtsdf).Error() ==
          ErrorCode::InvalidArgument);
    text::GlyphGeometry empty(fixture.allocator);
    CHECK(fixture.backend->GenerateDistanceField(empty, fixture.Request(true), mtsdf).Error() ==
          ErrorCode::Unsupported);
}

// 'e'는 윤곽 하나가 가로획에서 제 몸을 뚫어 풀지 않으면 교차 자리에 홈이 생긴다(Docs/Design/Font
// 14.8절). 푼 뒤에는 교차 자리 안쪽이 채움이다. Italic은 획이 거의 수평이라 따로 본다.
TEST(TextLayoutBackend_ResolvesSelfCrossingGlyphs) {
    // 홈이 보이는 해상도다. 화소 하나가 글꼴 단위 32다.
    constexpr uint32 Ppem = 64;
    constexpr const char* Paths[] = {
        RobotoPath, "Engine/Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/"
                    "Roboto-Italic.ttf"};
    for (const char* path : Paths) {
        Fixture fixture;
        CHECK(fixture.Open(path));
        if (fixture.face == nullptr) {
            return;
        }

        const uint32 glyph = fixture.face->GlyphIndex('e').Value();
        text::GlyphGeometry geometry(fixture.allocator);
        REQUIRE(static_cast<bool>(fixture.face->ExtractGeometry(glyph, geometry)));
        CHECK(geometry.contourEdgeEnds.Size() == 1);
        text::DistanceFieldRequest request = fixture.Request(true);
        request.ppem = Ppem;
        text::GlyphBitmap crossed(fixture.allocator);
        REQUIRE(
            static_cast<bool>(fixture.backend->GenerateDistanceField(geometry, request, crossed)));
        auto resolved = text::ResolveGlyphGeometry(geometry);
        REQUIRE(resolved);
        CHECK(resolved.Value() == text::GeometryResolution::Resolved &&
              geometry.contourEdgeEnds.Size() == 2);
        text::GlyphBitmap clean(fixture.allocator);
        REQUIRE(
            static_cast<bool>(fixture.backend->GenerateDistanceField(geometry, request, clean)));
        REQUIRE(crossed.width == clean.width && crossed.height == clean.height);

        // 비트맵 글자와 안팎을 견준다. 가운데가 완전히 덮였거나 빈 화소만 본다.
        text::GlyphBitmap coverage(fixture.allocator);
        constexpr float PointsPerPixel = 72.0f / 96.0f;
        REQUIRE(static_cast<bool>(fixture.face->Rasterize(
            {.glyphIndex = glyph, .size = Ppem * PointsPerPixel, .scale = 1.0f}, coverage)));
        const auto countWrong = [&coverage](const text::GlyphBitmap& field) noexcept {
            constexpr uint8 Covered = 255;
            int32 wrong = 0;
            for (int32 y = 0; y < static_cast<int32>(coverage.height); ++y) {
                for (int32 x = 0; x < static_cast<int32>(coverage.width); ++x) {
                    const uint8 value =
                        coverage
                            .pixels[static_cast<usize>(y) * coverage.width + static_cast<usize>(x)];
                    const int32 fieldX = x + coverage.bearingX - field.bearingX;
                    const int32 fieldY = y + field.bearingY - coverage.bearingY;
                    if ((value != 0 && value != Covered) || fieldX < 0 || fieldY < 0 ||
                        fieldX >= static_cast<int32>(field.width) ||
                        fieldY >= static_cast<int32>(field.height)) {
                        continue;
                    }

                    const uint8 distance = DistanceAt(field, fieldX, fieldY);
                    wrong += (value == Covered) != (distance >= DistanceMidpoint) ? 1 : 0;
                }
            }

            return wrong;
        };
        CHECK(countWrong(clean) == 0);

        // 푼 거리장은 교차 자리에서 더 깊다(홈은 채운 곳의 거리가 경계처럼 얕아지는 것이다).
        int32 deeper = 0;
        int32 shallower = 0;
        for (int32 y = 0; y < static_cast<int32>(clean.height); ++y) {
            for (int32 x = 0; x < static_cast<int32>(clean.width); ++x) {
                constexpr int32 Noticeable = 16;
                const int32 change = static_cast<int32>(DistanceAt(clean, x, y)) -
                                     static_cast<int32>(DistanceAt(crossed, x, y));
                deeper += change > Noticeable ? 1 : 0;
                shallower += change < -Noticeable ? 1 : 0;
            }
        }

        CHECK(deeper > 0 && shallower == 0);
    }
}

// 시험 글꼴의 글리프를 모두 풀 수 있다(CFF의 3차 곡선, 합성 글리프 포함). 한글은 많고 서로 비슷해
// 띄엄띄엄 본다.
TEST(TextLayoutBackend_ResolvesEveryTestGlyph) {
    struct Font {
        const char* path;
        uint32 stride = 1;
    };
    constexpr Font Fonts[] = {
        {RobotoPath},
        {"Engine/Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/"
         "RobotoCondensed-BoldItalic.ttf"},
        {"Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/Roboto-Ascii.otf"},
        {"Engine/Source/ThirdParty/TestFontNanumGothic/google-fonts-06bfe0d62a98/ofl/nanumgothic/"
         "NanumGothic-Regular.ttf",
         16}};
    for (const Font& font : Fonts) {
        Fixture fixture;
        CHECK(fixture.Open(font.path));
        if (fixture.face == nullptr) {
            return;
        }

        uint32 resolvedCount = 0;
        uint32 unresolvedCount = 0;
        text::GlyphGeometry geometry(fixture.allocator);
        for (uint32 glyph = 0;; glyph += font.stride) {
            const Result<void> extracted = fixture.face->ExtractGeometry(glyph, geometry);
            if (!extracted && extracted.Error() == ErrorCode::InvalidArgument) {
                break;
            }

            if (!extracted) {
                continue;
            }

            auto resolved = text::ResolveGlyphGeometry(geometry);
            REQUIRE(resolved);
            resolvedCount += resolved.Value() == text::GeometryResolution::Resolved ? 1 : 0;
            unresolvedCount += resolved.Value() == text::GeometryResolution::Unresolved ? 1 : 0;
        }

        CHECK(resolvedCount > 0 && unresolvedCount == 0);
    }
}

TEST(TextLayoutBackend_GlyphCacheDistanceFieldPlaceholders) {
    Fixture fixture;
    CHECK(fixture.Open(RobotoPath));
    if (fixture.face == nullptr) {
        return;
    }

    auto created = text::GlyphCache::TryCreate(fixture.allocator, *fixture.faces, {});
    if (!created) {
        CHECK(false);
        return;
    }

    text::GlyphCache& cache = *created.Value();
    const auto key = [&](uint32 codePoint, text::FontRasterMode mode,
                         float size = TestSize) noexcept {
        return text::GlyphKey{.face = fixture.id,
                              .glyphIndex = fixture.face->GlyphIndex(codePoint).Value(),
                              .size = size,
                              .scale = 1.0f,
                              .mode = mode,
                              .distanceFieldPpem = TestPpem};
    };

    // Msdf: 자리표시를 넣고 작업 하나가 남는다.
    auto placeholder = cache.FindOrAdd(key('I', text::FontRasterMode::Msdf));
    CHECK(placeholder && placeholder.Value().valid && placeholder.Value().distanceField);
    CHECK(placeholder && placeholder.Value().pending && cache.PendingDistanceFieldCount() == 1);
    CHECK(placeholder && placeholder.Value().content == text::FontAtlasContent::DistanceField);
    CHECK(placeholder && placeholder.Value().emInnerSpread == TestSpread &&
          placeholder.Value().emOuterSpread == TestSpread);
    // 목표 32 px = ppem이라 사각형 배율은 1이다(가장자리 반 화소를 뺀다).
    CHECK(placeholder &&
          placeholder.Value().quadWidth == static_cast<float>(placeholder.Value().rect.width - 1));
    CHECK(cache.Stats().distanceFieldPages == 1);

    // 25 pt(33 px)도 spread가 같은 2 화소로 올라가 같은 거리장을 쓴다.
    auto nearby = cache.FindOrAdd(key('I', text::FontRasterMode::Msdf, 25.0f));
    CHECK(nearby && placeholder && nearby.Value().rect == placeholder.Value().rect);
    CHECK(cache.PendingDistanceFieldCount() == 1);

    // 작업을 하면 같은 칸이 바뀌고 pending이 풀린다.
    if (placeholder) {
        auto before = cache.Texture(placeholder.Value().texture);
        text::AtlasRect dirty;
        CHECK(cache.TakeDirtyRegion(placeholder.Value().texture, dirty));
        auto ran = cache.RunPendingDistanceFields(8);
        CHECK(ran && ran.Value() == 1 && cache.PendingDistanceFieldCount() == 0);
        CHECK(cache.TakeDirtyRegion(placeholder.Value().texture, dirty) &&
              dirty == placeholder.Value().rect);
        CHECK(before && before.Value().atlas);
    }

    auto finished = cache.FindOrAdd(key('I', text::FontRasterMode::Msdf));
    CHECK(finished && !finished.Value().pending && placeholder &&
          finished.Value().rect == placeholder.Value().rect);

    // Sdf는 Alpha 페이지, SdfApproximation은 자리표시만 쓴다(작업 없음).
    auto single = cache.FindOrAdd(key('I', text::FontRasterMode::Sdf));
    CHECK(single && single.Value().distanceField &&
          single.Value().content == text::FontAtlasContent::Alpha);
    CHECK(cache.PendingDistanceFieldCount() == 1);
    auto approximate = cache.FindOrAdd(key('L', text::FontRasterMode::SdfApproximation));
    CHECK(approximate && approximate.Value().distanceField && !approximate.Value().pending);
    CHECK(cache.PendingDistanceFieldCount() == 1);

    // 거리장을 만들 수 없는 글리프(공백)는 비트맵으로 그린다.
    auto space = cache.FindOrAdd(key(' ', text::FontRasterMode::Msdf));
    CHECK(space && space.Value().valid && !space.Value().distanceField);

    // 생성 전에 flush되면 작업을 버린다.
    cache.RequestFlush();
    CHECK(cache.AdvanceFrame() && cache.PendingDistanceFieldCount() == 0);
    auto none = cache.RunPendingDistanceFields(8);
    CHECK(none && none.Value() == 0 && cache.Stats().glyphs == 0);
}

TEST(TextLayoutBackend_GlyphCacheDistanceFieldSpreadCategories) {
    // 목표 32 px에서 외곽선 2 화소는 바깥 spread 4 화소(1/8 em — ln은 외곽선 없는 1/16 em과 같은
    // 범주 -3), 6 화소는 8 화소(1/4 em — 범주 -2)다(UE GetSpreadCategory).
    constexpr float SameCategoryOutline = 2.0f;
    constexpr float OtherCategoryOutline = 6.0f;
    constexpr float WideSpread = 4.0f / 32.0f;
    constexpr float ThickSpread = 8.0f / 32.0f;

    Fixture fixture;
    CHECK(fixture.Open(RobotoPath));
    if (fixture.face == nullptr) {
        return;
    }

    auto created = text::GlyphCache::TryCreate(fixture.allocator, *fixture.faces, {});
    if (!created) {
        CHECK(false);
        return;
    }

    text::GlyphCache& cache = *created.Value();
    const auto key = [&](float outline) noexcept {
        return text::GlyphKey{.face = fixture.id,
                              .glyphIndex = fixture.face->GlyphIndex('I').Value(),
                              .size = TestSize,
                              .scale = 1.0f,
                              .outline = {.size = outline},
                              .mode = text::FontRasterMode::Msdf,
                              .distanceFieldPpem = TestPpem};
    };

    auto plain = cache.FindOrAdd(key(0.0f));
    CHECK(plain && plain.Value().emOuterSpread == TestSpread && plain.Value().pending);
    CHECK(cache.PendingDistanceFieldCount() == 1);

    // 같은 범주의 더 넓은 요청은 큰 spread로 새 칸을 만들어 항목을 바꾼다.
    auto outlined = cache.FindOrAdd(key(SameCategoryOutline));
    CHECK(outlined && outlined.Value().emOuterSpread == WideSpread &&
          outlined.Value().emInnerSpread == TestSpread && outlined.Value().pending);
    CHECK(outlined && plain && !(outlined.Value().rect == plain.Value().rect));
    CHECK(cache.PendingDistanceFieldCount() == 2);

    // 좁은 요청은 넓어진 항목을 그대로 쓴다(새 작업 없음).
    auto narrow = cache.FindOrAdd(key(0.0f));
    CHECK(narrow && outlined && narrow.Value().rect == outlined.Value().rect &&
          narrow.Value().emOuterSpread == WideSpread);
    CHECK(cache.PendingDistanceFieldCount() == 2);

    // 다른 범주는 따로 두고 기존 항목을 바꾸지 않는다.
    auto thick = cache.FindOrAdd(key(OtherCategoryOutline));
    CHECK(thick && thick.Value().emOuterSpread == ThickSpread);
    CHECK(cache.PendingDistanceFieldCount() == 3);
    auto wide = cache.FindOrAdd(key(SameCategoryOutline));
    CHECK(wide && outlined && wide.Value().rect == outlined.Value().rect);

    // 옛 칸의 작업(첫 작업)은 바뀐 항목의 pending을 풀지 않고, 제 작업이 푼다.
    auto first = cache.RunPendingDistanceFields(1);
    CHECK(first && first.Value() == 1);
    auto waiting = cache.FindOrAdd(key(SameCategoryOutline));
    CHECK(waiting && waiting.Value().pending);
    auto second = cache.RunPendingDistanceFields(1);
    CHECK(second && second.Value() == 1);
    auto finished = cache.FindOrAdd(key(SameCategoryOutline));
    CHECK(finished && !finished.Value().pending);
    CHECK(cache.PendingDistanceFieldCount() == 1);
}

} // namespace distance_field_tests_file
