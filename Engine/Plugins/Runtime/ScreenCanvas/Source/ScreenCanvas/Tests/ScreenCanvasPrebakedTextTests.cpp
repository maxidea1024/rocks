#include "ScreenCanvasTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Font/Font.h>
#include <WorldText/Tests/TextRenderBench.h>

// 미리 구운 글꼴로 화면에 쓰는 글자의 시험이다(Docs/Design/ScreenCanvas 5.3절). 글꼴은 월드 글자
// 시험의 것이다: em과 높이가 16화소이고 A는 폭 9에 칸 8 × 10, B는 폭 7에 칸 6 × 10이며 페이지가
// 다르다.
namespace rocks::screen_canvas_tests {

namespace {

using text_render_test::TestFonts;

// 12포인트가 16픽셀이라 배율이 1이다.
constexpr float BakedPoints = 12.0f;

ScreenTextOptions With(uint64 font) noexcept {
    ScreenTextOptions options;
    options.font.font = {asset_test::FixedId(font).value};
    options.font.size = BakedPoints;
    return options;
}

// 글꼴 에셋을 읽는 canvas다.
struct FontBench : CanvasBench {
    explicit FontBench(float distanceFieldRadius = 0.0f) noexcept : cooked(allocator) {
        if (source.ready) {
            source.EditFont().prebaked.distanceFieldRadius = distanceFieldRadius;
        }

        cooked = source.Cook();
        ready = !cooked.IsEmpty() && rig.Start(cooked.View(), {.refreshable = true});
        if (ready) {
            fonts.Begin(&rig.Manager());
        }
    }

    ~FontBench() noexcept {
        fonts.Clear();
    }

    // 부탁한 글꼴을 모두 읽고 다음 프레임을 시작한다.
    bool Settle() noexcept {
        const bool settled = rig.rig.Settle() && rig.rig.Pump();
        list.Clear();
        images.Begin(&assets);
        fonts.Begin(&rig.Manager());
        return settled;
    }

    // source는 rig보다 오래 산다.
    TestFonts source;
    Array<font_test::CookedAsset> cooked;
    font_test::FontManagerRig rig;
    bool ready = false;
};

} // namespace

TEST(ScreenCanvas_DrawsPrebakedText) {
    FontBench bench;
    REQUIRE(bench.ready);
    const ScreenTextOptions options = With(TestFonts::Plain);
    {
        // 읽는 동안에는 보이지 않고 오류가 아니다.
        ScreenCanvas canvas(bench.target);
        canvas.DrawText("AB", {10, 20}, options);
        CHECK(bench.Boxes().IsEmpty() && canvas.FirstError() == ErrorCode::None);
        CHECK(canvas.MeasureText("AB", options) == Vec2{});
    }

    REQUIRE(bench.Settle());
    ScreenCanvas canvas(bench.target);
    CHECK(canvas.MeasureText("AB", options) == Vec2(16, 16));
    canvas.DrawText("AB", {10, 20}, options);
    // 페이지가 달라 기록도 둘이다.
    REQUIRE(bench.Boxes().Size() == 2 && bench.list.Points().Size() == 12);
    CHECK((bench.Boxes()[0].resource == ui::UiTextureId{7, 1}));
    CHECK(bench.list.Points()[0].position == Vec2(10, 20));
    CHECK(bench.list.Points()[2].position == Vec2(18, 30));
    CHECK(bench.list.Points()[0].uv == Vec2(0.125f, 0.125f));
    CHECK(bench.list.Points()[6].position == Vec2(19, 20));

    // 가운데에 두 배로 쓰고 그림자를 먼저 깐다.
    bench.list.Clear();
    ScreenTextOptions large = options;
    large.scale = 2.0f;
    large.centerX = large.centerY = large.shadow = true;
    large.shadowColor = Blue;
    canvas.DrawText("A", {50, 50}, large);
    REQUIRE(bench.list.Points().Size() == 12);
    CHECK(bench.list.Points()[0].position == Vec2(42, 35) && bench.list.Points()[0].color == Blue);
    CHECK(bench.list.Points()[6].position == Vec2(41, 34) &&
          bench.list.Points()[8].position == Vec2(57, 54));
    CHECK(canvas.FirstError() == ErrorCode::None);
}

// 쓰는 페이지가 모두 준비되기 전에는 글자 일부만 보이지 않는다.
TEST(ScreenCanvas_PrebakedTextWaitsForPages) {
    FontBench bench;
    REQUIRE(bench.ready);
    const ScreenTextOptions options = With(TestFonts::Plain);
    ScreenCanvas canvas(bench.target);
    canvas.DrawText("AB", {}, options);
    REQUIRE(bench.Settle());
    bench.assets.ready = false;
    canvas.DrawText("AB", {}, options);
    CHECK(bench.Boxes().IsEmpty() && bench.assets.acquired == 2);
    // 크기는 페이지를 기다리지 않는다.
    CHECK(canvas.MeasureText("AB", options) == Vec2(16, 16));
    CHECK(canvas.FirstError() == ErrorCode::None);
}

TEST(ScreenCanvas_OutlinesDistanceFieldText) {
    FontBench bench(4.0f);
    REQUIRE(bench.ready);
    ScreenTextOptions options = With(TestFonts::Plain);
    options.font.outline.size = 2.0f;
    ScreenCanvas canvas(bench.target);
    canvas.DrawText("A", {}, options);
    REQUIRE(bench.Settle());
    canvas.DrawText("A", {}, options);
    REQUIRE(bench.Boxes().Size() == 2);
    const ui::PaintDistanceField& edge = bench.Boxes()[0].distanceField;
    const ui::PaintDistanceField& fill = bench.Boxes()[1].distanceField;
    CHECK(fill.mode == ui::PaintDistanceFieldMode::Sdf && !fill.multichannel);
    CHECK(fill.pixelSpread == 8.0f && fill.emSpread == 0.5f && fill.bias == 0.5f);
    // 반경 4화소 가운데 2화소다.
    CHECK(edge.bias == 0.25f && edge.pixelSpread == fill.pixelSpread);
    // 칸은 글자에 꼭 맞으므로 외곽선의 칸만 2화소씩 넓다. uv도 같은 비율로 넓다.
    const ui::PaintBox& wide = bench.Boxes()[0];
    const ui::PaintBox& tight = bench.Boxes()[1];
    CHECK(tight.geometry.size == Vec2(8, 10) && wide.geometry.size == Vec2(12, 14));
    CHECK(wide.uvStart.x == tight.uvStart.x - (tight.uvEnd.x - tight.uvStart.x) * 0.25f);
    CHECK(wide.uvEnd.x == tight.uvEnd.x + (tight.uvEnd.x - tight.uvStart.x) * 0.25f);

    // 구운 거리보다 두꺼우면 그 거리까지 그린다.
    bench.list.Clear();
    options.font.outline.size = 100.0f;
    canvas.DrawText("A", {}, options);
    REQUIRE(bench.Boxes().Size() == 2);
    CHECK(bench.Boxes()[0].distanceField.bias > 0.0f &&
          bench.Boxes()[0].distanceField.bias < 0.05f);
    // 넓힌 칸은 구울 때 적어 둔 여백을 넘지 않는다. 더 넓히면 이웃 글자가 보인다.
    CHECK(bench.Boxes()[0].geometry.size == Vec2(12, 14));
    CHECK(canvas.FirstError() == ErrorCode::None);
}

// 유한하지 않은 값은 기록하기 전에 거절한다. 기록하면 창 전체가 그려지지 않는다.
TEST(ScreenCanvas_RejectsBadTextValues) {
    const float notFinite = NumericLimits<float>::Max() * 2.0f;
    FontBench bench(4.0f);
    REQUIRE(bench.ready);
    ScreenTextOptions shadow = With(TestFonts::Plain);
    shadow.shadow = true;
    shadow.shadowOffset = {notFinite, 0};
    ScreenTextOptions tinted = With(TestFonts::Plain);
    tinted.shadow = true;
    tinted.shadowColor = {0, 0, 0, notFinite};
    ScreenTextOptions outlined = With(TestFonts::Plain);
    outlined.font.outline.size = 1.0f;
    outlined.font.outline.color = ui::ColorRef::Specified({notFinite, 0, 0, 1});
    {
        ScreenCanvas canvas(bench.target);
        canvas.DrawText("A", {}, With(TestFonts::Plain));
    }

    REQUIRE(bench.Settle());
    for (const ScreenTextOptions& options : {shadow, tinted, outlined}) {
        ScreenCanvas canvas(bench.target);
        canvas.DrawText("A", {}, options);
        CHECK(canvas.FirstError() == ErrorCode::InvalidArgument);
        CHECK(bench.Boxes().IsEmpty());
    }
}

// 필요할 때 그리는 글꼴은 UI 글꼴 서비스가 그리고, 잘못된 글꼴은 그리지 않는다.
TEST(ScreenCanvas_LeavesOtherFontsAlone) {
    FontBench bench;
    REQUIRE(bench.ready);
    const AssetId onDemand = asset_test::FixedId(TestFonts::OnDemand);
    const AssetId broken = asset_test::FixedId(TestFonts::Broken);
    REQUIRE(bench.fonts.Use(onDemand) && bench.fonts.Use(broken) && bench.Settle());
    CHECK(bench.fonts.Use(onDemand).Value()->state == ScreenCanvasFontState::OnDemand);
    CHECK(bench.fonts.Use(broken).Value()->state == ScreenCanvasFontState::Failed);
    ScreenCanvas canvas(bench.target);
    CHECK(canvas.MeasureText("AB", With(TestFonts::Broken)) == Vec2{});
    CHECK(canvas.MeasureText("AB", With(TestFonts::OnDemand)).x > 0.0f);
    CHECK(canvas.FirstError() == ErrorCode::None);
}

// 에디터에서 다시 저장한 글꼴은 새 판이 준비될 때까지 앞 판으로 그린다.
TEST(ScreenCanvas_RefreshesPrebakedFonts) {
    FontBench bench;
    TestFonts taller(2.0f);
    const auto cooked = taller.Cook();
    font_test::SavedFonts saved;
    REQUIRE(bench.ready && !cooked.IsEmpty() && saved.Cook(cooked.View()));
    const ScreenTextOptions options = With(TestFonts::Plain);
    ScreenCanvas canvas(bench.target);
    (void)canvas.MeasureText("A", options);
    REQUIRE(bench.Settle());
    CHECK(canvas.MeasureText("A", options) == Vec2(9, 16));
    REQUIRE(bench.rig.Refresh(saved, TestFonts::Plain));
    CHECK(canvas.MeasureText("A", options) == Vec2(9, 16));
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(bench.Settle());
        (void)canvas.MeasureText("A", options);
    }

    CHECK(canvas.MeasureText("A", options) == Vec2(9, 32));
}

// 한동안 쓰지 않은 글꼴을 놓고, 에셋을 읽는 곳이 바뀌면 모두 놓는다.
TEST(ScreenCanvas_ReleasesIdleFonts) {
    FontBench bench;
    REQUIRE(bench.ready);
    const AssetId plain = asset_test::FixedId(TestFonts::Plain);
    const AssetId tall = asset_test::FixedId(TestFonts::Tall);
    REQUIRE(bench.fonts.Use(plain) && bench.fonts.Use(tall));
    for (uint32 frame = 0; frame < ScreenCanvasFonts::IdleFrames; ++frame) {
        bench.fonts.Begin(&bench.rig.Manager());
        REQUIRE(bench.fonts.Use(tall));
    }

    CHECK(bench.fonts.Count() == 2);
    bench.fonts.Begin(&bench.rig.Manager());
    CHECK(bench.fonts.Count() == 1);
    bench.fonts.Begin(nullptr);
    CHECK(bench.fonts.Count() == 0);
    // 읽는 곳이 없으면 UI 글꼴 서비스에 맡긴다.
    CHECK(bench.fonts.Use(plain).Value() == nullptr);
}

} // namespace rocks::screen_canvas_tests
