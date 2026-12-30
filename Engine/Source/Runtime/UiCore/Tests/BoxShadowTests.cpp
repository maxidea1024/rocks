#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>

// 상자 그림자 기록 시험이다(Docs/Design/UiToolkit 45.3절 SH-BOX). 그림자 상자는 요소 사각형을
// offset만큼 옮기고 spread만큼 키운 둥근 상자이고, 그리는 사각형은 사방 ceil(3σ) 더 넓다.

namespace rocks::ui {

namespace {

constexpr Vec2 ShadowElementSize{40, 20};

bool ShadowNear(float a, float b) noexcept {
    return math::Abs(a - b) <= 0.001f;
}

// 모든 요청을 NotFound로 실패시키는 resolver다(brush 기록 실패 경로).
class MissingVectorResolver final : public VectorImageResolver {
public:
    Result<ResolvedVectorImage> Resolve(VectorImageKey, uint32, uint32) noexcept override {
        ++calls;
        return Result<ResolvedVectorImage>::Failure(ErrorCode::NotFound);
    }

    uint64 Revision() const noexcept override {
        return 0;
    }

    uint32 calls = 0;
};

} // namespace

// 그림자 상자·넓힌 사각형·UV·반경과 셰이더에 넘길 값(σ·offset·spread·원래 반경)을 기록한다.
TEST(UiCore_BoxShadowRecordsShadowBoxAndPaddedQuad) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry element = Geometry::Root(ShadowElementSize, {1, 0, 0, 1, 100, 50});
    const PaintBoxShadow shadow{.offset = {2, 3}, .blur = 4, .spread = 1, .color = {0, 0, 0, 0.5f}};
    REQUIRE(list.TryAddBoxShadow(element, {4, 4, 4, 4}, shadow, 3));
    REQUIRE(list.Boxes().Size() == 1);
    const PaintBox& box = list.Boxes()[0];

    // σ = 2, 넓힘 ceil(6) = 6, 그림자 상자 (42, 22) → 그리는 사각형 (54, 34).
    CHECK(box.layer == 3 && box.roundedBox && box.shadowSigma == 2);
    CHECK((box.roundedSize == Vec2{42, 22}));
    CHECK((box.geometry.size == Vec2{54, 34}));
    // 요소 변환(100, 50)에 offset - spread - 넓힘을 더한 자리다.
    CHECK((box.geometry.layout.Apply({}) == Vec2{100 + 2 - 1 - 6, 50 + 3 - 1 - 6}));
    CHECK(ShadowNear(box.uvStart.x, -6.0f / 42) && ShadowNear(box.uvStart.y, -6.0f / 22));
    CHECK(ShadowNear(box.uvEnd.x, 1 + 6.0f / 42) && ShadowNear(box.uvEnd.y, 1 + 6.0f / 22));
    CHECK((box.cornerRadius == Vec4{5, 5, 5, 5}));
    CHECK((box.shadowOffset == Vec2{2, 3}) && box.shadowSpread == 1);
    CHECK((box.shadowSourceRadius == Vec4{4, 4, 4, 4}));
    CHECK((box.color == LinearColor{0, 0, 0, 0.5f}));

    // blur 0은 최소 σ로 그린다(가장자리만 부드러운 단단한 그림자 — 넓힘 ceil(0.75) = 1).
    PaintList hard(allocator);
    REQUIRE(hard.TryAddBoxShadow(element, {}, {.color = {0, 0, 0, 1}}, 0));
    REQUIRE(hard.Boxes().Size() == 1);
    CHECK(hard.Boxes()[0].shadowSigma == MinBoxShadowSigma);
    CHECK((hard.Boxes()[0].geometry.size == Vec2{42, 22}));
}

// 그림자 모서리 반경은 CSS spread 반경식이다: 각진 모서리는 각진 채로, 반경 ≥ spread면 r +
// spread, 그보다 작으면 r + spread × (1 + (r/spread − 1)³), 음수 spread는 max(0, r + spread).
TEST(UiCore_BoxShadowSpreadsCornerRadiiLikeCss) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry element = Geometry::Root(ShadowElementSize, {});
    REQUIRE(list.TryAddBoxShadow(element, {0, 2, 8, 4}, {.spread = 4, .color = {0, 0, 0, 1}}, 0));
    REQUIRE(list.TryAddBoxShadow(element, {0, 2, 8, 4}, {.spread = -3, .color = {0, 0, 0, 1}}, 0));
    REQUIRE(list.Boxes().Size() == 2);
    const Vec4 grown = list.Boxes()[0].cornerRadius;
    CHECK(grown.x == 0);
    CHECK(ShadowNear(grown.y, 2 + 4 * (1 - 0.125f)));
    CHECK(ShadowNear(grown.z, 12) && ShadowNear(grown.w, 8));
    CHECK((list.Boxes()[1].cornerRadius == Vec4{0, 0, 5, 1}));
}

// 투명 색·크기 0 이하 그림자 상자는 기록하지 않는다(성공). 그릴 수 없는 값은 InvalidArgument이고
// 목록은 그대로다.
TEST(UiCore_BoxShadowSkipsEmptyAndRejectsBadValues) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry element = Geometry::Root(ShadowElementSize, {});
    REQUIRE(list.TryAddBoxShadow(element, {}, {.blur = 4, .color = {0, 0, 0, 0}}, 0));
    REQUIRE(list.TryAddBoxShadow(element, {}, {.spread = -10, .color = {0, 0, 0, 1}}, 0));
    CHECK(list.Boxes().IsEmpty());

    const float nan = platform::PlatformMath::QuietNaN<float>();
    CHECK(list.TryAddBoxShadow(element, {}, {.blur = -1, .color = {0, 0, 0, 1}}, 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        list.TryAddBoxShadow(element, {}, {.offset = {nan, 0}, .color = {0, 0, 0, 1}}, 0).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(list.TryAddBoxShadow(element, {-1, 0, 0, 0}, {.color = {0, 0, 0, 1}}, 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        list.TryAddBoxShadow(Geometry::Root({-1, 4}, {}), {}, {.color = {0, 0, 0, 1}}, 0).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(list.Boxes().IsEmpty());
}

// brush 그림자는 TryAddBrush만 brush 앞에 그린다. 둥근 상자는 그 반경(알약은 높이 절반), 다른
// 모드는 각진 사각형이다. 그림자 알파는 부르는 쪽 색 알파만 받는다(brush tint는 무관). 조각
// 그리기는 그림자를 그리지 않는다.
TEST(UiCore_BrushShadowPaintsBeforeTheBrushOnlyForWholeBrushes) {
    SystemAllocator allocator;
    const Geometry element = Geometry::Root(ShadowElementSize, {});
    Brush pill = Brush::PillBox({1, 0, 0, 1});
    pill.shadow = {.offset = {0, 2}, .blur = 2, .color = {0, 0, 0, 0.8f}};
    PaintList list(allocator);
    REQUIRE(list.TryAddBrush(element, pill, {1, 1, 1, 0.5f}, 0));
    REQUIRE(list.Boxes().Size() == 2);
    CHECK(list.Boxes()[0].shadowSigma == 1 && list.Boxes()[1].shadowSigma == 0);
    CHECK((list.Boxes()[0].shadowSourceRadius == Vec4{10, 10, 10, 10}));
    CHECK(ShadowNear(list.Boxes()[0].color.a, 0.4f) && list.Boxes()[0].color.r == 0);

    Brush image;
    image.shadow = pill.shadow;
    PaintList square(allocator);
    REQUIRE(square.TryAddBrush(element, image, {1, 1, 1, 1}, 0));
    REQUIRE(square.Boxes().Size() == 2);
    CHECK((square.Boxes()[0].shadowSourceRadius == Vec4{}));

    PaintList region(allocator);
    REQUIRE(region.TryAddBrushRegion(element, pill, {1, 1, 1, 1}, 0, {{}, {10, 20}}));
    REQUIRE(region.Boxes().Size() == 1);
    CHECK(region.Boxes()[0].shadowSigma == 0);

    // 그림자 값이 무효인 brush는 InvalidArgument이고 아무것도 기록하지 않는다.
    Brush broken = pill;
    broken.shadow.blur = -1;
    PaintList rejected(allocator);
    CHECK(rejected.TryAddBrush(element, broken, {1, 1, 1, 1}, 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rejected.Boxes().IsEmpty());
}

// brush 기록이 실패하면 먼저 넣은 그림자도 걷어 목록이 그대로다. 벡터 brush는 resolver가
// 없으면 brush도 그림자도 그리지 않는다(그림자만 남지 않는다).
TEST(UiCore_BrushShadowRollsBackWithTheBrush) {
    SystemAllocator allocator;
    const Geometry element = Geometry::Root(ShadowElementSize, {});
    Brush vector = Brush::Vector(VectorImageKey::FromPath("Common/Missing"), ShadowElementSize);
    vector.shadow = {.offset = {0, 2}, .blur = 2, .color = {0, 0, 0, 1}};

    PaintList list(allocator);
    REQUIRE(list.TryAddBrush(element, Brush::RoundedBox({1, 1, 1, 1}, 2), {1, 1, 1, 1}, 0));
    REQUIRE(list.TryAddBrush(element, vector, {1, 1, 1, 1}, 0));
    CHECK(list.Boxes().Size() == 1);

    MissingVectorResolver resolver;
    list.SetVectorImageResolver(&resolver);
    CHECK(list.TryAddBrush(element, vector, {1, 1, 1, 1}, 0).Error() == ErrorCode::NotFound);
    CHECK(resolver.calls == 1);
    REQUIRE(list.Boxes().Size() == 1);
    CHECK(list.Boxes()[0].shadowSigma == 0);
}

// 그림자 값이 다른 둥근 상자는 한 명령에 묶지 않는다(상수가 명령마다다).
TEST(UiCore_BoxShadowCommandsSplitOnShadowValues) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry element = Geometry::Root(ShadowElementSize, {});
    REQUIRE(list.TryAddBoxShadow(element, {}, ShadowElevationLow.Resolve(list.Theme(), {}), 0));
    REQUIRE(list.TryAddBoxShadow(element, {}, ShadowElevationLow.Resolve(list.Theme(), {}), 0));
    REQUIRE(list.TryAddBoxShadow(element, {}, ShadowElevationHigh.Resolve(list.Theme(), {}), 0));
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    REQUIRE(batch.Commands().Size() == 2);
    CHECK(batch.Commands()[0].shadowSigma == ShadowElevationLow.blur / BoxShadowBlurPerSigma);
    CHECK(batch.Commands()[1].shadowSigma == ShadowElevationHigh.blur / BoxShadowBlurPerSigma);
    CHECK((batch.Commands()[1].shadowOffset == ShadowElevationHigh.offset));
}

} // namespace rocks::ui
