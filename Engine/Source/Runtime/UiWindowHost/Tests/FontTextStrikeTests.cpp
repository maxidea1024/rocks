#include "../../TextLayoutBackend/Tests/TextLibrariesTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayout/GlyphCache.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>

// 정해진 크기의 비트맵(strike)만 가진 글꼴을 FontText로 놓는 시험이다(Docs/Design/Font 6.5절):
// 글자가 strike보다 크면 atlas의 화소는 그대로이고 그리는 자리만 bitmapRenderScale만큼 커진다.

namespace rocks::ui {

namespace font_text_strike_file {

// strike 하나(109 ppem)만 가진 이모지 글꼴이다.
constexpr const char* EmojiPath =
    "Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/NotoColorEmoji-U1F600.ttf";
constexpr StringView GrinningFace = "\xF0\x9F\x98\x80";
// 96 DPI에서 256 px과 512 px이라 둘 다 strike보다 크다. 24 pt는 32 px라 strike보다 작다.
constexpr float LargeSize = 192.0f;
constexpr float SmallSize = 24.0f;
constexpr float SmallPixels = 32.0f;

bool Near(float value, float expected) noexcept {
    return math::Abs(value - expected) <= 1e-2f;
}

struct Fixture {
    SystemAllocator allocator;
    NullUiRenderer renderer{allocator};
    FontText font{allocator, renderer};

    bool Initialize() noexcept {
        if (!textlayouttest::EnsureTextLibraries()) {
            return false;
        }

        auto backend = text::CreateTextBackend({.allocator = &allocator});
        Array<uint8> bytes(allocator);
        if (!backend || !textlayouttest::ReadTestFile(EmojiPath, bytes)) {
            return false;
        }

        auto data = text::FontFaceData::TryCreate(allocator, bytes.View());
        if (!data) {
            return false;
        }

        const text::CompositeTypefaceEntry entries[] = {
            {.name = "Regular", .face = {.data = Move(data.Value())}}};
        return static_cast<bool>(
            font.Initialize(Move(backend.Value()), {.defaultTypeface = entries}));
    }

    Result<PaintGlyph> Shape(float size) noexcept {
        TextLabel label(allocator);
        if (auto shaped = font.SetText(label, GrinningFace, {.size = size}); !shaped) {
            return Result<PaintGlyph>::Failure(shaped.Error());
        }

        return label.ShapedGlyphs().Size() == 1
                   ? Result<PaintGlyph>::Success(label.ShapedGlyphs()[0].glyph)
                   : Result<PaintGlyph>::Failure(ErrorCode::NotFound);
    }
};

// 그리는 폭과 atlas에서 읽는 화소 폭의 비다(1이면 확대하지 않는다).
float DrawScale(const PaintGlyph& glyph) noexcept {
    const float texels =
        (glyph.uv.max.x - glyph.uv.min.x) * static_cast<float>(text::DefaultColorAtlasSize);
    return glyph.size.x / texels;
}

} // namespace font_text_strike_file

TEST(UiWindowHost_FontTextEnlargesBitmapStrikes) {
    using namespace font_text_strike_file;
    Fixture fixture;
    REQUIRE(fixture.Initialize());
    const auto small = fixture.Shape(SmallSize);
    const auto large = fixture.Shape(LargeSize);
    const auto twice = fixture.Shape(LargeSize * 2);
    REQUIRE(small && large && twice);
    CHECK(Near(DrawScale(small.Value()), 1.0f));
    CHECK(small.Value().size.x < SmallPixels * 2);

    // 크기가 두 배면 같은 화소를 두 배로 그린다.
    const PaintGlyph& glyph = large.Value();
    CHECK(DrawScale(glyph) > 1.5f && Near(DrawScale(twice.Value()), DrawScale(glyph) * 2.0f));
    CHECK(Near(twice.Value().size.x, glyph.size.x * 2.0f) &&
          Near(twice.Value().size.y, glyph.size.y * 2.0f));
    CHECK(Near(twice.Value().source.penOffset.x, glyph.source.penOffset.x * 2.0f) &&
          Near(twice.Value().source.penOffset.y, glyph.source.penOffset.y * 2.0f));
    // 첫 글자라 펜은 x 0이다.
    CHECK(Near(glyph.position.x + glyph.source.penOffset.x, 0.0f));

    // 배율 2로 다시 래스터한 자리는 두 배 크기의 글자와 같다.
    const auto resolved = fixture.font.Resolve(glyph.source, 2.0f, {});
    REQUIRE(resolved);
    CHECK(Near(resolved.Value().size.x, twice.Value().size.x) &&
          Near(resolved.Value().size.y, twice.Value().size.y));
    CHECK(Near(resolved.Value().offset.x, -twice.Value().source.penOffset.x) &&
          Near(resolved.Value().offset.y, -twice.Value().source.penOffset.y));
}

} // namespace rocks::ui
