#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Effects/ShadowBox.h>
#include <UiFramework/Layout/Frame.h>

// ShadowBox 시험이다(Docs/Design/UiToolkit 45.3절 6항). 크기는 자식과 같고, 그림자를 자식보다
// 먼저 그리며, 아직 없는 모양(Content)은 InvalidArgument다.

namespace rocks::ui {

namespace {

constexpr Vec2 ShadowCardSize{60, 30};

} // namespace

TEST(UiFramework_ShadowBoxPaintsShadowBehindItsContent) {
    SystemAllocator allocator;
    ElementBuildScope scope(allocator);
    auto root =
        Build<ShadowBox>({.content = Make<Frame>({.brush = Brush::RoundedBox({1, 1, 1, 1}, 6),
                                                  .desiredSize = ShadowCardSize}),
                          .shadow = ShadowElevationMedium,
                          .cornerRadius = {6, 6, 6, 6}});
    REQUIRE(root);
    ShadowBox& box = *root.Value();
    REQUIRE(box.Prepass(1));
    // 그림자는 배치에 영향이 없다(CSS와 같다).
    CHECK((box.GetDesiredSize() == ShadowCardSize));
    REQUIRE(box.Arrange(Geometry::Root(ShadowCardSize, {})));
    PaintList list(allocator);
    REQUIRE(box.Paint(list, 0));
    REQUIRE(list.Boxes().Size() == 2);
    const PaintBox& shadow = list.Boxes()[0];
    CHECK(shadow.shadowSigma == ShadowElevationMedium.blur / BoxShadowBlurPerSigma);
    CHECK((shadow.shadowOffset == ShadowElevationMedium.offset));
    CHECK((shadow.shadowSourceRadius == Vec4{6, 6, 6, 6}));
    CHECK((shadow.color == ShadowElevationMedium.color.value));
    // 그림자 사각형은 자기 경계 밖으로 나간다.
    CHECK(shadow.geometry.size.x > ShadowCardSize.x && shadow.geometry.size.y > ShadowCardSize.y);
    CHECK(list.Boxes()[1].shadowSigma == 0);

    // 투명 그림자는 그리지 않는다.
    REQUIRE(box.SetShadow({}));
    list.Clear();
    REQUIRE(box.Paint(list, 0));
    CHECK(list.Boxes().Size() == 1);
}

// 그림자 값만 바꿔도 다시 그리고 그리기 캐시가 새 상수로 명령을 낸다(정점만 갱신하는 길로 옛
// 상수가 남지 않는다). 같은 값을 다시 넣으면 다시 그리지 않는다.
TEST(UiFramework_ShadowBoxRepaintsOnlyWhenItsValuesChange) {
    SystemAllocator allocator;
    auto content = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto box = SharedPtr<ShadowBox>::TryMake(allocator, allocator);
    REQUIRE(content && box);
    REQUIRE(content.Value()->Construct(
        {.brush = Brush::RoundedBox({1, 1, 1, 1}, 6), .desiredSize = ShadowCardSize}));
    REQUIRE(box.Value()->Construct(
        {.content = content.Value(), .shadow = ShadowElevationLow, .cornerRadius = {6, 6, 6, 6}}));
    Application application(allocator);
    application.SetRoot(box.Value());
    const Geometry viewport = Geometry::Root(ShadowCardSize, {});
    auto frame = application.UpdatePaintCache(viewport, 1);
    REQUIRE(frame);
    DrawBatch batch(allocator);
    REQUIRE(batch.Update(*frame.Value()));
    REQUIRE(batch.Commands().Size() == 2);
    CHECK((batch.Commands()[0].shadowOffset == ShadowElevationLow.offset));

    // 같은 값은 그리기를 무효로 하지 않는다.
    REQUIRE(box.Value()->SetShadow(ShadowElevationLow));
    REQUIRE(box.Value()->SetCornerRadius({6, 6, 6, 6}));
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(frame.Value()->LastUpdate().paintCalls == 0);

    // offset만 다른 그림자(정점 수·자원 같음)는 명령 상수까지 새 값이다.
    BoxShadow moved = ShadowElevationLow;
    moved.offset = {3, 5};
    REQUIRE(box.Value()->SetShadow(moved));
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(frame.Value()->LastUpdate().paintCalls > 0);
    REQUIRE(batch.Update(*frame.Value()));
    REQUIRE(batch.Commands().Size() == 2);
    CHECK((batch.Commands()[0].shadowOffset == Vec2{3, 5}));

    // 반경만 바꿔도 다시 그리고 원래 반경 상수가 새 값이다.
    REQUIRE(box.Value()->SetCornerRadius({2, 2, 2, 2}));
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(frame.Value()->LastUpdate().paintCalls > 0);
    REQUIRE(batch.Update(*frame.Value()));
    REQUIRE(batch.Commands().Size() == 2);
    CHECK((batch.Commands()[0].shadowSourceRadius == Vec4{2, 2, 2, 2}));
}

TEST(UiFramework_ShadowBoxRejectsUnsupportedShapesAndBadValues) {
    SystemAllocator allocator;
    ShadowBox box(allocator);
    CHECK(box.SetShape(ShadowShape::Content).Error() == ErrorCode::InvalidArgument);
    CHECK(box.GetShape() == ShadowShape::Box);
    CHECK(box.SetShadow({.blur = -1}).Error() == ErrorCode::InvalidArgument);
    CHECK(box.SetCornerRadius({-1, 0, 0, 0}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(box.SetShadow(ShadowElevationLow));
    CHECK(box.GetShadow() == ShadowElevationLow);

    ElementBuildScope scope(allocator);
    auto content = Build<ShadowBox>({.shape = ShadowShape::Content});
    CHECK(!content && content.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::ui
