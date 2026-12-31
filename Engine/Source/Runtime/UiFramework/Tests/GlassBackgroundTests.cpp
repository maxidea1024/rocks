#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/StyleSet.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>

// 바탕을 유리로 그리는 길의 시험이다(Docs/Design/UiToolkit 43.11절): 기록 순서와 색조, 외곽선만
// 남은 brush, 끈 뒤의 기록, 잘못된 스타일, 메뉴의 바탕.

namespace rocks::ui {

namespace glass_background_tests_file {

constexpr LinearColor Fill{0.2f, 0.3f, 0.4f, 0.5f};
constexpr LinearColor Line{0.6f, 0.6f, 0.6f, 1};
constexpr Vec4 Radii{8, 8, 8, 8};

GlassStyle TintedGlass() noexcept {
    GlassStyle glass;
    glass.tint = {1, 0, 0, 0.8f};
    glass.cornerSmoothing = 0;
    return glass;
}

SharedPtr<Frame> MakeFrame(SystemAllocator& allocator, const Brush& brush) noexcept {
    auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
    const bool ready = frame && frame.Value()->SetBrush(brush) && frame.Value()->Prepass(1) &&
                       frame.Value()->ArrangeIfNeeded(Geometry::Root({100, 40}, {}));
    return ready ? frame.Value() : SharedPtr<Frame>();
}

} // namespace glass_background_tests_file

using namespace glass_background_tests_file;

// 그림자, 유리, 외곽선 순서다. 채움은 유리의 색조가 되고 외곽선 기록에는 남지 않는다.
TEST(UiFramework_GlassBackgroundKeepsTheShadowAndTheOutline) {
    SystemAllocator allocator;
    Brush brush = Brush::RoundedBox(Fill, 8, Line, 1);
    brush.shadow.color = {0, 0, 0, 0.5f};
    brush.shadow.blur = 6;
    const auto frame = MakeFrame(allocator, brush);
    REQUIRE(frame && frame->SetGlass(TintedGlass()));
    REQUIRE(frame->GetGlass() != nullptr && *frame->GetGlass() == TintedGlass());

    PaintList list(allocator);
    REQUIRE(frame->OnPaint(list, 3));
    REQUIRE(list.Boxes().Size() == 3 && list.Glass().Size() == 1);
    CHECK(list.Boxes()[0].operation == PaintOperation::Draw);
    CHECK(list.Boxes()[1].operation == PaintOperation::Glass);
    CHECK(list.Boxes()[2].operation == PaintOperation::Draw && list.Boxes()[2].color.a == 0);
    const GlassPaint& glass = list.Glass()[0];
    CHECK(glass.shape.cornerRadius == Radii && glass.opacity == 1);
    CHECK(glass.style.tint == LinearColor(Fill.r, Fill.g, Fill.b, 0.8f * Fill.a));
    CHECK(glass.style.blurStrength == TintedGlass().blurStrength);
}

// 바탕의 색이 아니라 투명도만 가진 요소 색은 유리의 세기가 된다.
TEST(UiFramework_GlassBackgroundFollowsTheColorOfTheFrame) {
    SystemAllocator allocator;
    const auto frame = MakeFrame(allocator, Brush::RoundedBox(Fill, 8));
    REQUIRE(frame && frame->SetGlass(TintedGlass()));
    frame->SetColor({0.5f, 1, 1, 0.25f});
    PaintList list(allocator);
    REQUIRE(frame->OnPaint(list, 0));
    // 외곽선이 없으면 유리 하나뿐이다.
    REQUIRE(list.Boxes().Size() == 1 && list.Glass().Size() == 1);
    CHECK(list.Glass()[0].opacity == 0.25f);
    CHECK(list.Glass()[0].style.tint.r == Fill.r * 0.5f);
}

// 바탕이 없는 틀은 유리 스타일의 색조 그대로다.
TEST(UiFramework_GlassBackgroundWithoutABrushUsesTheTint) {
    SystemAllocator allocator;
    Brush none;
    none.mode = BrushMode::None;
    const auto frame = MakeFrame(allocator, none);
    REQUIRE(frame && frame->SetGlass(TintedGlass()));
    PaintList list(allocator);
    REQUIRE(frame->OnPaint(list, 0));
    REQUIRE(list.Glass().Size() == 1);
    CHECK(list.Glass()[0].style.tint == TintedGlass().tint);
    CHECK(list.Glass()[0].shape.cornerRadius == Vec4{});
}

// 끄면 전과 같은 기록이다. 잘못된 스타일은 거부하고 그대로 있다.
TEST(UiFramework_GlassBackgroundCanBeTurnedOff) {
    SystemAllocator allocator;
    const Brush brush = Brush::RoundedBox(Fill, 8, Line, 1);
    const auto frame = MakeFrame(allocator, brush);
    REQUIRE(frame);
    GlassStyle bad;
    bad.thickness = -1;
    CHECK(frame->SetGlass(bad).Error() == ErrorCode::InvalidArgument);
    CHECK(frame->GetGlass() == nullptr);
    REQUIRE(frame->SetGlass(TintedGlass()));
    CHECK(frame->SetGlass(bad).Error() == ErrorCode::InvalidArgument);
    CHECK(frame->GetGlass() != nullptr);

    REQUIRE(frame->SetGlass({}));
    PaintList list(allocator);
    REQUIRE(frame->OnPaint(list, 0));
    CHECK(frame->GetGlass() == nullptr && list.Glass().IsEmpty());
    REQUIRE(list.Boxes().Size() == 1);
    CHECK(list.Boxes()[0].color == Fill);
}

// 메뉴는 스타일의 유리로 그린다. 스타일 모음은 잘못된 유리를 받지 않는다.
TEST(UiFramework_GlassBackgroundOfMenus) {
    SystemAllocator allocator;
    Application app(allocator);
    MenuStyle style = DefaultMenuStyle();
    style.glass = TintedGlass();
    const auto context =
        SharedPtr<MenuContext>::TryMake(allocator, allocator, app, MenuLabelFactory{}, style);
    REQUIRE(context);
    const auto panel =
        SharedPtr<MenuPanel>::TryMake(allocator, allocator, context.Value(), nullptr);
    REQUIRE(panel && panel.Value()->Prepass(1) &&
            panel.Value()->ArrangeIfNeeded(Geometry::Root({100, 40}, {})));
    PaintList list(allocator);
    REQUIRE(panel.Value()->OnPaint(list, 0));
    REQUIRE(list.Glass().Size() == 1);
    CHECK(list.Glass()[0].style.thickness == TintedGlass().thickness);

    StyleSet styles(allocator);
    CHECK(styles.Set("Glass", style));
    style.glass->rimWidth = -1;
    CHECK(styles.Set("Bad", style).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::ui
