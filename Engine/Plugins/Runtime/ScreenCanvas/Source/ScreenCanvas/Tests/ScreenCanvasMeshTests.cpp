#include "ScreenCanvasTestSupport.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>

// 그림을 입힌 삼각형과 섞는 방법의 시험이다(Docs/Design/ScreenCanvas 5.3절).
namespace rocks::screen_canvas_tests {

namespace {

constexpr ScreenVertex Corner[] = {
    {{10, 10}, Red, {0, 0}}, {{30, 10}, Blue, {1, 0}}, {{10, 30}, {1, 1, 1, 0.5f}, {0, 1}}};

} // namespace

TEST(ScreenCanvas_DrawsTriangles) {
    CanvasBench bench;
    ScreenCanvas canvas(bench.target);
    canvas.FillTriangles(Corner, ui::PaintBlend::Additive);
    canvas.DrawTriangles(TextureAsset, Corner);
    canvas.DrawMaterialTriangles(MaterialAsset, Corner);
    REQUIRE(bench.Boxes().Size() == 3 && bench.list.Points().Size() == 9);
    CHECK(bench.Boxes()[0].resource.IsNull() && bench.Boxes()[0].blend == ui::PaintBlend::Additive);
    CHECK((bench.Boxes()[1].resource == ui::UiTextureId{5, 1}));
    CHECK((bench.Boxes()[2].material == ui::UiMaterialId{6, 1}));
    CHECK(bench.list.Points()[4] == Corner[1]);
    CHECK(canvas.FirstError() == ErrorCode::None);

    // 아직 읽는 그림은 빠지고 오류가 아니다.
    bench.assets.ready = false;
    canvas.DrawTriangles(TextureAsset, Corner);
    CHECK(bench.Boxes().Size() == 3 && canvas.FirstError() == ErrorCode::None);
}

TEST(ScreenCanvas_RejectsBadTriangles) {
    const float notFinite = NumericLimits<float>::Max() * 2.0f;
    const ScreenVertex broken[] = {Corner[0], Corner[1], {{notFinite, 0}}};
    CanvasBench bench;
    {
        ScreenCanvas canvas(bench.target);
        canvas.FillTriangles(Span<const ScreenVertex>(Corner, 2));
        CHECK(canvas.FirstError() == ErrorCode::InvalidArgument);
    }

    {
        ScreenCanvas canvas(bench.target);
        canvas.FillTriangles(broken);
        CHECK(canvas.FirstError() == ErrorCode::InvalidArgument);
    }

    {
        // 머티리얼을 텍스처로 그리지 못한다.
        ScreenCanvas canvas(bench.target);
        canvas.DrawTriangles(MaterialAsset, Corner);
        CHECK(canvas.FirstError() == ErrorCode::InvalidArgument);
    }

    CHECK(bench.Boxes().IsEmpty());
}

// 기록 하나에 담지 못하는 점은 삼각형을 자르지 않고 나눈다.
TEST(ScreenCanvas_SplitsManyTriangles) {
    constexpr usize Count = ui::MaxPaintLinePoints / 3 * 3 + 3;
    CanvasBench bench;
    Array<ScreenVertex> vertices(bench.allocator);
    REQUIRE(vertices.TryResize(Count));
    ScreenCanvas canvas(bench.target);
    canvas.FillTriangles(vertices.View());
    CHECK(canvas.FirstError() == ErrorCode::None);
    CHECK(bench.Boxes().Size() == 2 && bench.list.Points().Size() == Count);

    // 뒤 묶음이 잘못이면 앞 묶음도 남기지 않는다.
    vertices[Count - 1].position.x = NumericLimits<float>::Max() * 2.0f;
    canvas.FillTriangles(vertices.View());
    CHECK(canvas.FirstError() == ErrorCode::InvalidArgument);
    CHECK(bench.Boxes().Size() == 2);
}

TEST(ScreenCanvas_BlendsImages) {
    const Box2<float> rect(Vec2(10, 10), Vec2(20, 30));
    CanvasBench bench;
    ScreenCanvas canvas(bench.target);
    canvas.DrawTexture(TextureAsset, rect,
                       {.uvStart = {1, 0}, .uvEnd = {0, 1}, .blend = ui::PaintBlend::Modulate});
    REQUIRE(bench.Boxes().Size() == 1);
    const ui::PaintBox& box = bench.Boxes()[0];
    CHECK(box.blend == ui::PaintBlend::Modulate);
    // 뒤집은 그림은 뒤집힌 uv 그대로다.
    CHECK(box.uvStart == Vec2(1, 0) && box.uvEnd == Vec2(0, 1));
    CHECK(canvas.FirstError() == ErrorCode::None);

    canvas.DrawMaterial(MaterialAsset, rect, {.blend = ui::PaintBlend::Additive});
    CHECK(bench.Boxes().Size() == 1 && canvas.FirstError() == ErrorCode::InvalidArgument);
}

} // namespace rocks::screen_canvas_tests
