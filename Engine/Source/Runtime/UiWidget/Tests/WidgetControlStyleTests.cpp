#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/GameWidgetStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/Slider.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
#include <UiWidget/Controls/SliderWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

TEST(UiWidget_ButtonEventsAndBorderImageStyleSurviveRebuilds) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x554957, 94});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto treeRef = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(treeRef);
    auto owned = objects.ResolveForWrite<WidgetTree>(access, treeRef.Value().Handle());
    REQUIRE(owned);
    auto& tree = *owned.Value().Get().Value();
    auto buttonRef = tree.ConstructWidget(objects, GeneratedType<ButtonWidget>::Id(), "Button");
    auto borderRef = tree.ConstructWidget(objects, GeneratedType<BorderWidget>::Id(), "Border");
    auto imageRef = tree.ConstructWidget(objects, GeneratedType<ImageWidget>::Id(), "Image");
    REQUIRE(buttonRef && borderRef && imageRef);
    auto b = objects.ResolveForWrite<ButtonWidget>(access, buttonRef.Value().Handle());
    auto p = objects.ResolveForWrite<BorderWidget>(access, borderRef.Value().Handle());
    auto i = objects.ResolveForWrite<ImageWidget>(access, imageRef.Value().Handle());
    REQUIRE(b && p && i);
    auto& button = *b.Value().Get().Value();
    auto& border = *p.Value().Get().Value();
    auto& image = *i.Value().Get().Value();
    REQUIRE(border.SetPadding({2, 3, 4, 5}));
    Brush brush{};
    brush.imageSize = {11, 13};
    brush.mirrorX = true;
    REQUIRE(image.SetBrush(brush));
    REQUIRE(image.SetTint({0, 1, 0, 1}));
    CHECK(image.GetBrush().mirrorX && image.GetBrush().tint == image.Tint());
    REQUIRE(border.SetBrush(brush));
    REQUIRE(border.AddChild(objects, imageRef.Value().Handle()));
    REQUIRE(button.AddAlignedChild(objects, borderRef.Value().Handle(), {}));
    REQUIRE(button.SetBackgroundColor({1, 0.5f, 1, 1}));
    CHECK(button.GetBackgroundColor() == LinearColor(1, 0.5f, 1, 1));
    // 기본은 게임 위젯 스타일 "Button"이다(UE DefaultStyleCache·UMGCoreStyle — UiToolkit 20.11절).
    CHECK(button.GetStyle() == GameButtonStyle());
    REQUIRE(button.SetStyle(PrimaryButtonStyle()));
    ButtonStyle bad = DefaultButtonStyle();
    bad.normalPadding = {-1, 0, 0, 0};
    CHECK(!button.SetStyle(bad));
    CHECK(button.GetStyle() == PrimaryButtonStyle());
    uint32 presses = 0, releases = 0;
    REQUIRE(button.OnPressed().TryAddLambda([&]() noexcept { ++presses; }));
    REQUIRE(button.OnReleased().TryAddLambda([&]() noexcept { ++releases; }));
    auto original = button.TakeElement(objects);
    REQUIRE(original);
    REQUIRE(original.Value()->Arrange(Geometry::Root({50, 30}, {})));
    // 버튼 스타일 여백 (12, 1.5, 12, 1.5)과 테두리 여백 (2, 3, 4, 5) 안쪽이다.
    CHECK(image.CachedElement()->GetGeometry().size == Vec2(50 - 24 - 6, 30 - 3 - 8));
    CHECK(StaticElementCast<Button>(*original.Value()).GetStyle() == PrimaryButtonStyle());
    CHECK(StaticElementCast<Button>(*original.Value()).GetColor() == LinearColor(1, 0.5f, 1, 1));
    CHECK(original.Value()->SendKey(0, input::InputEvent::KeyDown(input::Key::Enter)).IsHandled());
    CHECK(button.IsPressed() && presses == 1);
    CHECK(original.Value()->SendKey(0, input::InputEvent::KeyUp(input::Key::Enter)).IsHandled());
    CHECK(!button.IsPressed() && releases == 1);
    button.ReleaseElements();
    auto rebuilt = button.TakeElement(objects);
    REQUIRE(rebuilt);
    CHECK(rebuilt.Value() != original.Value());
    original.Value()->OnMouseEnter(0);
    CHECK(!button.IsHovered());
    CHECK(border.GetBrush().mirrorX && image.GetBrush().imageSize == Vec2(11, 13));
}

// 리소스 없는 ImageWidget은 imageSize 크기의 tint 단색이다(UE UImage 기본 brush — 색 칸, UiToolkit
// 53장 개정 37). BrushMode::None을 넣으면 크기도 그림도 없다.
TEST(UiWidget_ImageWithoutResourceIsATintedBox) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x554957, 96});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto made = objects.NewObject<ImageWidget>(access, GeneratedType<ImageWidget>::Id());
    REQUIRE(made);
    auto borrow = objects.ResolveForWrite<ImageWidget>(access, made.Value().Handle());
    REQUIRE(borrow);
    ImageWidget& image = *borrow.Value().Get().Value();
    CHECK(image.GetBrush().mode == BrushMode::Image);
    REQUIRE(image.SetImageSize({20, 18}));
    REQUIRE(image.SetTint({0.2f, 0.4f, 0.6f, 1}));
    auto element = image.TakeElement(objects);
    REQUIRE(element);
    REQUIRE(element.Value()->Prepass(1));
    CHECK(element.Value()->GetDesiredSize() == Vec2(20, 18));
    REQUIRE(element.Value()->Arrange(Geometry::Root({20, 18}, {})));
    PaintList list(allocator);
    REQUIRE(element.Value()->Paint(list, 0));
    CHECK(list.Boxes().Size() == 1);

    REQUIRE(image.SetBrush(Brush{.mode = BrushMode::None, .imageSize = {20, 18}}));
    REQUIRE(element.Value()->Prepass(1));
    CHECK(element.Value()->GetDesiredSize() == Vec2());
}

TEST(UiWidget_SliderTakesTheGameWidgetSliderStyle) {
    // UE USlider WidgetStyle = DefaultStyleCache의 UMGCoreStyle "Slider"(UiToolkit 20.11절).
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x554957, 95});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto treeRef = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(treeRef);
    auto owned = objects.ResolveForWrite<WidgetTree>(access, treeRef.Value().Handle());
    REQUIRE(owned);
    auto& tree = *owned.Value().Get().Value();
    auto sliderRef = tree.ConstructWidget(objects, GeneratedType<SliderWidget>::Id(), "Slider");
    REQUIRE(sliderRef);
    auto s = objects.ResolveForWrite<SliderWidget>(access, sliderRef.Value().Handle());
    REQUIRE(s);
    auto live = s.Value().Get().Value()->TakeElement(objects);
    REQUIRE(live);
    CHECK(StaticElementCast<Slider>(*live.Value()).GetStyle() == GameSliderStyle());
}

TEST(UiWidget_WidgetEventsReachEverySubscriberAndDropLateElementEvents) {
    // UW9f(UiToolkit 21.5a절): Widget 사건은 리플렉션 Event다 — 구독이 여럿이면 모두 받고(UE
    // multicast OnClicked), 해제된 Element가 뒤늦게 보낸 사건은 재구성된 Widget에 가지 않는다.
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x554957, 99});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto treeRef = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(treeRef);
    auto owned = objects.ResolveForWrite<WidgetTree>(access, treeRef.Value().Handle());
    REQUIRE(owned);
    auto buttonRef = owned.Value().Get().Value()->ConstructWidget(
        objects, GeneratedType<ButtonWidget>::Id(), "Button");
    REQUIRE(buttonRef);
    auto b = objects.ResolveForWrite<ButtonWidget>(access, buttonRef.Value().Handle());
    REQUIRE(b);
    auto& button = *b.Value().Get().Value();
    uint32 first = 0, second = 0;
    REQUIRE(button.OnClicked().TryAddLambda([&first]() noexcept { ++first; }));
    REQUIRE(button.OnClicked().TryAddLambda([&second]() noexcept { ++second; }));
    const auto click = [](Element& element) noexcept {
        (void)element.SendKey(0, input::InputEvent::KeyDown(input::Key::Enter));
        (void)element.SendKey(0, input::InputEvent::KeyUp(input::Key::Enter));
    };
    auto original = button.TakeElement(objects);
    REQUIRE(original);
    click(*original.Value());
    CHECK(first == 1 && second == 1);
    // 다시 만든 뒤 옛 Element의 클릭은 버린다.
    button.ReleaseElements();
    auto rebuilt = button.TakeElement(objects);
    REQUIRE(rebuilt);
    click(*original.Value());
    CHECK(first == 1 && second == 1);
    click(*rebuilt.Value());
    CHECK(first == 2 && second == 2);
}

TEST(UiWidget_WidgetEventBindingIsDroppedWhenItsTargetIsDestroyed) {
    // UW9f(UiToolkit 21.5a절): 리플렉션 바인딩(Event::TryBind)은 대상의 handle만 쥔다 — 대상을
    // 파괴하면 발행이 그 바인딩을 부르지 않고 지운다(EventReflection ED7, UE dynamic delegate의
    // 약한 대상). 같은 이벤트의 native 구독은 그대로 받는다.
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    REQUIRE(GeneratedType<reflection_fixture::CallTarget>::Register(types));
    ObjectRegistry objects(allocator, types, {0x554957, 100});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto treeRef = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(treeRef);
    auto owned = objects.ResolveForWrite<WidgetTree>(access, treeRef.Value().Handle());
    REQUIRE(owned);
    auto buttonRef = owned.Value().Get().Value()->ConstructWidget(
        objects, GeneratedType<ButtonWidget>::Id(), "Button");
    REQUIRE(buttonRef);
    auto made = objects.NewObject<reflection_fixture::CallTarget>(
        access, TypeIdOf<reflection_fixture::CallTarget>(), {}, {});
    REQUIRE(made);
    const ObjectHandle target = made.Value().Handle();
    // CallTarget::Relay는 total에 1을 더한다(인자 없는 리플렉션 함수).
    Guid relay{};
    {
        auto type = types.Acquire(TypeIdOf<reflection_fixture::CallTarget>());
        REQUIRE(type);
        for (const FunctionSchema& function : type.Value().Schema().functions) {
            if (StringView(function.name.Data(), function.name.Size()) == "Relay") {
                relay = function.id;
            }
        }
    }

    REQUIRE(relay != Guid{});
    const auto totalOf = [&]() noexcept {
        auto borrowed = objects.Resolve<reflection_fixture::CallTarget>(access, target);
        return borrowed ? borrowed.Value().Get().Value()->total : -1;
    };
    auto b = objects.ResolveForWrite<ButtonWidget>(access, buttonRef.Value().Handle());
    REQUIRE(b);
    auto& button = *b.Value().Get().Value();
    uint32 native = 0;
    REQUIRE(button.OnClicked().TryAddLambda([&native]() noexcept { ++native; }));
    REQUIRE(button.OnClicked().TryBind(objects, access, target, relay));
    CHECK(button.OnClicked().BindingCount() == 1);
    auto element = button.TakeElement(objects);
    REQUIRE(element);
    const auto click = [&]() noexcept {
        (void)element.Value()->SendKey(0, input::InputEvent::KeyDown(input::Key::Enter));
        (void)element.Value()->SendKey(0, input::InputEvent::KeyUp(input::Key::Enter));
    };
    click();
    CHECK(native == 1 && totalOf() == 1);
    // 대상을 파괴한다(파괴 요청 — 살아 있지 않은 대상의 바인딩은 발행이 지운다, ED7). 바인딩은
    // 대상을 붙잡지 않는다.
    made.Value().Reset();
    REQUIRE(objects.RequestDestroy(access, target));
    click();
    CHECK(native == 2);
    CHECK(button.OnClicked().BindingCount() == 0);
    CHECK(totalOf() != 2);
    button.ReleaseElements();
}

} // namespace rocks::ui
