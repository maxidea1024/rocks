#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

// Widget 스타일 저장 시험이다(Docs/Design/UiToolkit 51.5절 "Widget 스타일 저장").
namespace rocks::ui {

namespace {

constexpr LinearColor ProgressStyleTestRed{0.85f, 0.16f, 0.14f, 1};
constexpr LinearColor ProgressStyleTestBackground{0.005f, 0.005f, 0.006f, 1};
constexpr Vec2 ProgressStyleTestMarqueeSize{24, 10};

// 흰 채움·어두운 바탕·marquee 크기를 정한 HUD식 모양이다.
WidgetProgressBarStyle ProgressStyleTestHudStyle() noexcept {
    WidgetProgressBarStyle style;
    style.backgroundImage.tint = ProgressStyleTestBackground;
    style.marqueeImage.imageSize = ProgressStyleTestMarqueeSize;
    return style;
}

} // namespace

TEST(UiWidget_WidgetBrushConvertsToStyleBrush) {
    // 기본값은 UE FSlateBrush 기본(Image, 흰색, 32×32)과 외곽선 기본(높이 절반)이다.
    auto plain = ToStyleBrush(WidgetBrush{});
    REQUIRE(plain);
    CHECK(plain.Value().mode == BrushMode::Image);
    CHECK(plain.Value().fill == ColorRef::Specified({1, 1, 1, 1}));
    CHECK(plain.Value().imageSize == Vec2(32, 32));
    CHECK(plain.Value().rounding == BrushRounding::HalfHeight);
    CHECK(plain.Value().resource == SlotHandle{});

    WidgetBrush rounded;
    rounded.drawAs = WidgetBrushDrawType::RoundedBox;
    rounded.tint = {0.2f, 0.3f, 0.4f, 0.5f};
    rounded.rounding = WidgetBrushRounding::FixedRadius;
    rounded.cornerRadii = {4, 5, 6, 7};
    rounded.outlineColor = {1, 0, 0, 1};
    rounded.outlineWidth = 1.5f;
    rounded.margin = {0.25f, 0.1f, 0.25f, 0.1f};
    auto box = ToStyleBrush(rounded);
    REQUIRE(box);
    CHECK(box.Value().mode == BrushMode::RoundedBox);
    CHECK(box.Value().fill == ColorRef::Specified({0.2f, 0.3f, 0.4f, 0.5f}));
    CHECK(box.Value().outlineColor == ColorRef::Specified({1, 0, 0, 1}));
    CHECK(box.Value().outlineWidth == 1.5f);
    CHECK(box.Value().cornerRadii == Vec4(4, 5, 6, 7));
    CHECK(box.Value().rounding == BrushRounding::Fixed);
    CHECK(box.Value().margin == Vec4(0.25f, 0.1f, 0.25f, 0.1f));

    // 그리기 방식은 UE 번호에서 Element 층 BrushMode로 바뀐다.
    const struct {
        WidgetBrushDrawType drawAs;
        BrushMode mode;
    } modes[] = {{WidgetBrushDrawType::NoDrawType, BrushMode::None},
                 {WidgetBrushDrawType::Box, BrushMode::Box},
                 {WidgetBrushDrawType::Border, BrushMode::Border},
                 {WidgetBrushDrawType::Image, BrushMode::Image}};
    for (const auto& entry : modes) {
        WidgetBrush brush;
        brush.drawAs = entry.drawAs;
        auto converted = ToStyleBrush(brush);
        REQUIRE(converted);
        CHECK(converted.Value().mode == entry.mode);
    }
}

TEST(UiWidget_WidgetBrushRejectsValuesTheElementCannotDraw) {
    WidgetBrush brush;
    brush.tint = {platform::PlatformMath::QuietNaN<float>(), 0, 0, 1};
    CHECK(ToStyleBrush(brush).Error() == ErrorCode::InvalidArgument);
    brush = {};
    brush.imageSize = {-1, 4};
    CHECK(ToStyleBrush(brush).Error() == ErrorCode::InvalidArgument);
    brush = {};
    brush.margin = {0.6f, 0, 0.6f, 0};
    CHECK(ToStyleBrush(brush).Error() == ErrorCode::InvalidArgument);
    brush = {};
    brush.outlineWidth = -1;
    CHECK(ToStyleBrush(brush).Error() == ErrorCode::InvalidArgument);
    brush = {};
    brush.cornerRadii = {0, -2, 0, 0};
    CHECK(ToStyleBrush(brush).Error() == ErrorCode::InvalidArgument);
    brush = {};
    brush.drawAs = static_cast<WidgetBrushDrawType>(9);
    CHECK(ToStyleBrush(brush).Error() == ErrorCode::InvalidArgument);
    brush = {};
    brush.rounding = static_cast<WidgetBrushRounding>(7);
    CHECK(ToStyleBrush(brush).Error() == ErrorCode::InvalidArgument);

    // 모양 하나라도 못 바꾸면 전체가 거부된다.
    WidgetProgressBarStyle style;
    style.marqueeImage.imageSize = {4, -1};
    CHECK(ToProgressBarStyle(style).Error() == ErrorCode::InvalidArgument);
}

TEST(UiWidget_ProgressBarWidgetStyleSurvivesTemplateAndKeepsFillColor) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x554957, 151});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto assetRef = objects.NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
    REQUIRE(assetRef);
    auto assetBorrow = objects.ResolveForWrite<WidgetAsset>(access, assetRef.Value().Handle());
    REQUIRE(assetBorrow);
    auto* asset = assetBorrow.Value().Get().Value();
    REQUIRE(asset->Initialize(objects));
    auto treeBorrow = objects.ResolveForWrite<WidgetTree>(access, asset->Tree());
    REQUIRE(treeBorrow);
    auto* tree = treeBorrow.Value().Get().Value();
    auto made = tree->ConstructWidget(objects, GeneratedType<ProgressBarWidget>::Id(), "Health");
    REQUIRE(made);
    REQUIRE(tree->SetRoot(objects, made.Value().Handle()));
    auto barBorrow = objects.ResolveForWrite<ProgressBarWidget>(access, made.Value().Handle());
    REQUIRE(barBorrow);
    ProgressBarWidget& bar = *barBorrow.Value().Get().Value();

    // 정하지 않으면 비어 있고 Element는 기본(앱) 모양이다.
    CHECK(!bar.GetWidgetStyle());
    {
        auto live = bar.TakeElement(objects);
        REQUIRE(live);
        CHECK(StaticElementCast<ProgressBar>(*live.Value()).GetStyle() ==
              DefaultProgressBarStyle());
        bar.ReleaseElements();
    }

    // 잘못된 모양은 거부하고 아무것도 바꾸지 않는다.
    WidgetProgressBarStyle bad;
    bad.fillImage.tint = {platform::PlatformMath::QuietNaN<float>(), 1, 1, 1};
    CHECK(bar.SetWidgetStyle(bad).Error() == ErrorCode::InvalidArgument);
    CHECK(!bar.GetWidgetStyle());

    const WidgetProgressBarStyle hud = ProgressStyleTestHudStyle();
    REQUIRE(bar.SetWidgetStyle(hud));
    REQUIRE(bar.SetFillColor(ProgressStyleTestRed));
    REQUIRE(bar.SetValue(0.5f));
    REQUIRE(bar.GetWidgetStyle());
    CHECK(*bar.GetWidgetStyle() == hud);

    // 저장(template byte 복사) 뒤 인스턴스의 Element가 그 모양이다.
    auto compiled = asset->Compile(objects, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(objects);
    REQUIRE(instance);
    auto screen = objects.ResolveForWrite<UserWidget>(access, instance.Value().Handle());
    REQUIRE(screen);
    auto host = screen.Value().Get().Value()->TakeElement(objects);
    REQUIRE(host);
    auto* element = host.Value()->ChildAt(0);
    REQUIRE(element);
    auto& copied = StaticElementCast<ProgressBar>(*element);
    auto expected = ToProgressBarStyle(hud);
    REQUIRE(expected);
    CHECK(copied.GetStyle() == expected.Value());

    // 흰 채움 × 채움 색 = 채움 색(UE FillImage tint 흰색 + FillColorAndOpacity).
    REQUIRE(copied.Arrange(Geometry::Root({100, 12}, {})));
    PaintList list(allocator);
    REQUIRE(copied.OnPaint(list, 0));
    REQUIRE(list.Boxes().Size() == 2);
    CHECK(list.Boxes()[0].color == ProgressStyleTestBackground);
    CHECK(list.Boxes()[1].color == ProgressStyleTestRed);
    // marquee 이미지 크기가 원하는 크기 바닥이다.
    CHECK(copied.ComputeDesiredSize(1).y >= ProgressStyleTestMarqueeSize.y);

    // 만든 뒤 바꿔도 살아 있는 Element에 간다.
    auto live = bar.TakeElement(objects);
    REQUIRE(live);
    WidgetProgressBarStyle blue = hud;
    blue.fillImage.tint = {0, 0, 1, 1};
    REQUIRE(bar.SetWidgetStyle(blue));
    auto expectedBlue = ToProgressBarStyle(blue);
    REQUIRE(expectedBlue);
    CHECK(StaticElementCast<ProgressBar>(*live.Value()).GetStyle() == expectedBlue.Value());
}

} // namespace rocks::ui
