#include "../../TextLayoutBackend/Tests/TextLibrariesTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayout/FontTypes.h>
#include <TextLayout/GlyphCache.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>

// FontText 거리장 글자 경로 시험이다(Docs/Design/UiToolkit 49.2절 UO1b1–UO1b3). 실제 Roboto로
// 셰이핑해 face 설정·정책으로 고른 모드, 배치 값(uv 반 texel 안쪽·펜 기준 위치·spread·bias·em
// 크기 — UE ElementBatcher 3447–3461행), 배율·외곽선 resolve, skew(UE GetClampSkew ±5)를 본다.

namespace rocks::ui {

namespace font_text_distance_field_file {

constexpr const char* RobotoPath = "Engine/Source/ThirdParty/TestFontRoboto/"
                                   "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";
// 24 pt는 96 DPI 32 px다.
constexpr float LabelSize = 24.0f;
constexpr float ResolveScale = 2.0f;
// 배율 2에서 외곽선 1(2 px)은 거리장 ppem 40의 2의 거듭제곱 반 spread(4 px = 0.1 em) 안이라 있던
// 거리장을 그대로 쓰고, 외곽선 4(8 px)는 바깥 spread를 넓힌 거리장을 만든다.
constexpr float SmallOutline = 1.0f;
constexpr float WideOutline = 4.0f;
constexpr float ValueTolerance = 1e-3f;
constexpr float HalfTexel = 0.5f;
constexpr float Skew = 0.5f;
constexpr float TooLargeSkew = 9.0f;
constexpr float SkewLimit = 5.0f;

bool Near(float value, float expected) noexcept {
    return math::Abs(value - expected) <= ValueTolerance;
}

// value × size의 소수 부분이다(칸 경계에서 반 texel 안쪽이면 0.5).
float TexelFraction(float value, float size) noexcept {
    const float texels = value * size;
    return texels - math::Floor(texels);
}

// glyph를 그리는 상자다. 텍스처와 UV만 채운다.
PaintBox BoxOf(const PaintGlyph& glyph) noexcept {
    PaintBox box;
    box.resource = glyph.resource;
    box.uvStart = glyph.uv.min;
    box.uvEnd = glyph.uv.max;
    return box;
}

struct Fixture {
    SystemAllocator allocator;
    NullUiRenderer renderer{allocator};
    FontText font{allocator, renderer};

    // Roboto 하나를 Regular로 연다. distanceField가 참이면 face 거리장 설정을 켠다.
    bool Initialize(bool distanceField) noexcept {
        if (!textlayouttest::EnsureTextLibraries()) {
            return false;
        }

        auto backend = text::CreateTextBackend({.allocator = &allocator});
        if (!backend) {
            return false;
        }

        Array<uint8> bytes(allocator);
        if (!textlayouttest::ReadTestFile(RobotoPath, bytes)) {
            return false;
        }

        auto data =
            text::FontFaceData::TryCreate(allocator, Span<const uint8>(bytes.Data(), bytes.Size()));
        if (!data) {
            return false;
        }

        text::FontDistanceFieldSettings settings;
        settings.enabled = distanceField;
        const text::CompositeTypefaceEntry regular[] = {
            {.name = "Regular", .face = {.data = Move(data.Value()), .distanceField = settings}}};
        return static_cast<bool>(
            font.Initialize(Move(backend.Value()), {.defaultTypeface = regular}));
    }

    // "H" 한 글자를 style로 셰이핑한 글리프다.
    Result<PaintGlyph> ShapeH(const FontStyle& style) noexcept {
        TextLabel label(allocator);
        if (auto shaped = font.SetText(label, "H", style); !shaped) {
            return Result<PaintGlyph>::Failure(shaped.Error());
        }

        if (label.ShapedGlyphs().Size() != 1) {
            return Result<PaintGlyph>::Failure(ErrorCode::NotFound);
        }

        return Result<PaintGlyph>::Success(label.ShapedGlyphs()[0].glyph);
    }
};

text::FontRasterPolicy Policy(text::FontRasterMode mode) noexcept {
    text::FontRasterPolicy policy;
    policy.mode = mode;
    return policy;
}

// face 설정이 켜지고 정책이 Msdf면 셰이핑한 글리프가 MTSDF 자리다: 목표 크기 quad를 펜 기준으로
// 놓고, uv는 칸 가장자리에서 반 texel 안쪽, pixelSpread = emSpread × 거리장 ppem(UE 3457행), 외곽선
// 없는 bias는 안·바깥 spread가 같아 0.5, emSize는 목표 ppem이다. 배율·외곽선 resolve는 그 배율의
// 목표 ppem과 넓힌 바깥 spread를 준다. 정책이 Bitmap이거나 face 설정이 꺼지면 비트맵이다.
TEST(UiWindowHost_FontTextPlacesDistanceFieldGlyphs) {
    Fixture fixture;
    REQUIRE(fixture.Initialize(true));
    fixture.font.SetRasterPolicy(Policy(text::FontRasterMode::Msdf));
    auto shaped = fixture.ShapeH({.size = LabelSize});
    REQUIRE(shaped);
    const PaintGlyph& glyph = shaped.Value();
    const PaintDistanceField& field = glyph.distanceField;
    const float targetPpem = static_cast<float>(text::ComputeFontPixelSize(LabelSize, 1.0f));
    const float fieldPpem = static_cast<float>(text::FontDistanceFieldSettings{}.msdfPpem.medium);
    CHECK(field.mode == PaintDistanceFieldMode::Msdf);
    CHECK(field.multichannel);
    CHECK(field.emSpread > 0);
    CHECK(Near(field.pixelSpread, field.emSpread * fieldPpem));
    CHECK(Near(field.bias, 0.5f));
    CHECK(Near(field.emSize, targetPpem));
    CHECK(!glyph.resource.IsNull());

    // uv는 칸 가장자리에서 반 texel 안쪽이고, quad는 그 칸을 목표 ppem ÷ 거리장 ppem 배율로 늘린
    // 크기다.
    const float atlas = static_cast<float>(text::DefaultDistanceFieldAtlasSize);
    CHECK(Near(TexelFraction(glyph.uv.min.x, atlas), HalfTexel));
    CHECK(Near(TexelFraction(glyph.uv.min.y, atlas), HalfTexel));
    CHECK(Near(TexelFraction(glyph.uv.max.x, atlas), HalfTexel));
    CHECK(Near(TexelFraction(glyph.uv.max.y, atlas), HalfTexel));
    CHECK(Near(glyph.size.x, (glyph.uv.max.x - glyph.uv.min.x) * atlas * targetPpem / fieldPpem));
    CHECK(Near(glyph.size.y, (glyph.uv.max.y - glyph.uv.min.y) * atlas * targetPpem / fieldPpem));

    // 펜 위치(첫 글자라 x 0)에서 위로 bearing만큼 올라가고, 바깥 spread가 기준선 아래로 내려온다.
    const Vec2 pen = glyph.position + glyph.source.penOffset;
    CHECK(Near(pen.x, 0));
    CHECK(glyph.position.y < pen.y);
    CHECK(glyph.position.y + glyph.size.y > pen.y);
    CHECK(glyph.source.resolver == &fixture.font);
    CHECK(glyph.source.size == LabelSize);
    CHECK(glyph.source.skew == 0);

    // 배율 2로 resolve하면 그 배율의 목표 ppem이고, 바깥 spread는 외곽선 화소를 덮는다. 외곽선 1은
    // 반올림한 spread 안이라 같은 거리장(bias 0.5)이고, 외곽선 4는 바깥 spread가 안쪽보다 넓다.
    const float scaledPpem =
        static_cast<float>(text::ComputeFontPixelSize(LabelSize, ResolveScale));
    auto narrow = fixture.font.Resolve(glyph.source, ResolveScale, {SmallOutline, false, false});
    REQUIRE(narrow);
    const PaintDistanceField& same = narrow.Value().distanceField;
    CHECK(same.mode == PaintDistanceFieldMode::Msdf);
    CHECK(Near(same.emSize * ResolveScale, scaledPpem));
    CHECK(Near(same.emSpread, field.emSpread));
    CHECK(Near(same.bias, 0.5f));
    CHECK(same.bias * same.emSpread >= SmallOutline * ResolveScale / scaledPpem);

    auto resolved = fixture.font.Resolve(glyph.source, ResolveScale, {WideOutline, false, false});
    REQUIRE(resolved);
    const PaintDistanceField& wide = resolved.Value().distanceField;
    CHECK(wide.mode == PaintDistanceFieldMode::Msdf);
    CHECK(Near(wide.emSize * ResolveScale, scaledPpem));
    CHECK(Near(wide.pixelSpread, wide.emSpread * fieldPpem));
    CHECK(wide.bias > 0.5f && wide.bias < 1.0f);
    CHECK(wide.bias * wide.emSpread >= WideOutline * ResolveScale / scaledPpem);
    CHECK(!resolved.Value().resource.IsNull());

    fixture.font.SetRasterPolicy(Policy(text::FontRasterMode::Bitmap));
    auto bitmap = fixture.ShapeH({.size = LabelSize});
    REQUIRE(bitmap);
    CHECK(bitmap.Value().distanceField.mode == PaintDistanceFieldMode::None);

    Fixture disabled;
    REQUIRE(disabled.Initialize(false));
    disabled.font.SetRasterPolicy(Policy(text::FontRasterMode::Msdf));
    auto plain = disabled.ShapeH({.size = LabelSize});
    REQUIRE(plain);
    CHECK(plain.Value().distanceField.mode == PaintDistanceFieldMode::None);
}

// skew는 UE처럼 ±5로 잘라 source에 싣는다. 비트맵은 skew로 래스터해 넓어지고, 거리장은 skew와
// 무관한 한 거리장을 쓴다(정점이 기울인다 — 49.2절 UO1b3). 유한하지 않은 skew는 InvalidArgument다.
// run 글꼴의 skew도 같다.
TEST(UiWindowHost_FontTextCarriesTheSkew) {
    Fixture fixture;
    REQUIRE(fixture.Initialize(true));

    auto upright = fixture.ShapeH({.size = LabelSize});
    auto slanted = fixture.ShapeH({.size = LabelSize, .skew = Skew});
    REQUIRE(upright);
    REQUIRE(slanted);
    CHECK(slanted.Value().source.skew == Skew);
    CHECK(slanted.Value().size.x > upright.Value().size.x);

    auto clampedHigh = fixture.ShapeH({.size = LabelSize, .skew = TooLargeSkew});
    auto clampedLow = fixture.ShapeH({.size = LabelSize, .skew = -TooLargeSkew});
    REQUIRE(clampedHigh);
    REQUIRE(clampedLow);
    CHECK(clampedHigh.Value().source.skew == SkewLimit);
    CHECK(clampedLow.Value().source.skew == -SkewLimit);

    auto rejected =
        fixture.ShapeH({.size = LabelSize, .skew = platform::PlatformMath::QuietNaN<float>()});
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);

    fixture.font.SetRasterPolicy(Policy(text::FontRasterMode::Msdf));
    auto field = fixture.ShapeH({.size = LabelSize});
    auto slantedField = fixture.ShapeH({.size = LabelSize, .skew = Skew});
    REQUIRE(field);
    REQUIRE(slantedField);
    CHECK(slantedField.Value().distanceField.mode == PaintDistanceFieldMode::Msdf);
    CHECK(slantedField.Value().source.skew == Skew);
    CHECK((slantedField.Value().uv.min == field.Value().uv.min));
    CHECK((slantedField.Value().size == field.Value().size));

    TextLabel label(fixture.allocator);
    const TextShapeRun runs[] = {{.byteEnd = 1, .font = {.size = LabelSize, .skew = Skew}}};
    REQUIRE(fixture.font.ShapeRuns(label, "H", runs, {.defaultFont = {.size = LabelSize}}));
    REQUIRE(label.ShapedGlyphs().Size() == 1);
    CHECK(label.ShapedGlyphs()[0].glyph.source.skew == Skew);
    const TextShapeRun badRuns[] = {
        {.byteEnd = 1,
         .font = {.size = LabelSize, .skew = platform::PlatformMath::Infinity<float>()}}};
    CHECK(
        fixture.font.ShapeRuns(label, "H", badRuns, {.defaultFont = {.size = LabelSize}}).Error() ==
        ErrorCode::InvalidArgument);
}

// 그리는 글리프의 것만 기다린다. 같은 페이지의 다른 글리프가 거리장을 기다려도 거짓이다.
TEST(UiWindowHost_FontTextWaitsOnlyForDrawnGlyphs) {
    Fixture fixture;
    REQUIRE(fixture.Initialize(true));
    fixture.font.SetRasterPolicy(Policy(text::FontRasterMode::Msdf));
    auto shaped = fixture.ShapeH({.size = LabelSize});
    REQUIRE(shaped);
    const PaintBox drawn[] = {BoxOf(shaped.Value())};
    CHECK(fixture.font.HasPendingGlyphs(drawn));
    REQUIRE(fixture.font.FinishPendingDistanceFields());
    REQUIRE(fixture.font.Upload());
    CHECK(!fixture.font.HasPendingGlyphs(drawn));

    TextLabel other(fixture.allocator);
    REQUIRE(fixture.font.SetText(other, "W", {.size = LabelSize}));
    REQUIRE(other.ShapedGlyphs().Size() == 1);
    REQUIRE(fixture.font.Upload());
    CHECK(fixture.font.PendingDistanceFieldCount() > 0);
    const PaintBox waiting[] = {BoxOf(other.ShapedGlyphs()[0].glyph)};
    CHECK(fixture.font.HasPendingGlyphs(waiting));
    CHECK(!fixture.font.HasPendingGlyphs(drawn));
    // 글꼴의 텍스처를 쓰지 않는 상자는 기다리지 않는다.
    const PaintBox plain[] = {PaintBox{}};
    CHECK(!fixture.font.HasPendingGlyphs(plain));
}

// 셰이핑한 거리장 글리프는 자리표시이고 생성 작업이 남는다(49.2절 UO1b4). Pump가 Task를 띄우고,
// Task가 끝난 뒤 Pump가 반영해 참을 낸다. Finish gate는 남은 작업을 모두 끝낸다. Initialize 전과
// 비트맵 정책에는 작업이 없다.
TEST(UiWindowHost_FontTextGeneratesDistanceFieldsInATask) {
    Fixture idle;
    auto before = idle.font.PumpDistanceFields();
    REQUIRE(before);
    CHECK(!before.Value());
    CHECK(idle.font.PendingDistanceFieldCount() == 0 && !idle.font.HasPendingGlyphs({}));
    REQUIRE(idle.font.FinishPendingDistanceFields());

    Fixture fixture;
    REQUIRE(fixture.Initialize(true));
    fixture.font.SetRasterPolicy(Policy(text::FontRasterMode::Msdf));
    auto shaped = fixture.ShapeH({.size = LabelSize});
    REQUIRE(shaped);
    CHECK(fixture.font.PendingDistanceFieldCount() > 0);

    auto started = fixture.font.PumpDistanceFields();
    REQUIRE(started);
    CHECK(!started.Value());
    REQUIRE(fixture.font.WaitDistanceFieldTask());
    auto replaced = fixture.font.PumpDistanceFields();
    REQUIRE(replaced);
    CHECK(replaced.Value());
    CHECK(fixture.font.PendingDistanceFieldCount() == 0);
    // 거리장을 만들었어도 올리기 전에는 화면에 쓸 수 없다.
    const PaintBox drawn[] = {BoxOf(shaped.Value())};
    CHECK(fixture.font.HasPendingGlyphs(drawn));
    REQUIRE(fixture.font.Upload());
    CHECK(!fixture.font.HasPendingGlyphs(drawn));
    auto quiet = fixture.font.PumpDistanceFields();
    REQUIRE(quiet);
    CHECK(!quiet.Value());

    // 다른 spread 범주(넓은 외곽선)의 거리장은 새 작업이고, Finish가 기다림 없이 끝낸다.
    auto wide =
        fixture.font.Resolve(shaped.Value().source, ResolveScale, {WideOutline, false, false});
    REQUIRE(wide);
    CHECK(fixture.font.PendingDistanceFieldCount() > 0);
    REQUIRE(fixture.font.FinishPendingDistanceFields());
    CHECK(fixture.font.PendingDistanceFieldCount() == 0);

    Fixture bitmap;
    REQUIRE(bitmap.Initialize(true));
    bitmap.font.SetRasterPolicy(Policy(text::FontRasterMode::Bitmap));
    REQUIRE(bitmap.ShapeH({.size = LabelSize}));
    CHECK(bitmap.font.PendingDistanceFieldCount() == 0);
}

} // namespace font_text_distance_field_file

} // namespace rocks::ui
