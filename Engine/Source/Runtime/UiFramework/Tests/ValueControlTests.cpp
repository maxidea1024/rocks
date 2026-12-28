#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/InputKeySelector.h>
#include <UiFramework/Application/InputAdapter.h>
#include <UiFramework/Scrolling/ScrollBar.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

TEST(UiFramework_ScrollBarKeepsGrabPointAndClampsToContentEnd) {
    SystemAllocator allocator;
    ScrollBar bar(allocator);
    // 길이 200, 손잡이 50(최소 35보다 길다), 이동 150, 손잡이 시작 150 x (0.25 / 0.75) = 50.
    REQUIRE(bar.Arrange(Geometry::Root({12, 200}, {})));
    REQUIRE(bar.SetState(0.25f, 0.25f));
    float position = -1;
    bar.SetOnScrolled(
        Delegate<void(float)>::CreateLambda([&](float value) noexcept { position = value; }));
    // 손잡이 안(60)을 잡으면 잡은 점(10)을 유지한다: (130 - 10) / 150 x 0.75 = 0.6.
    CHECK(bar.OnPointerEvent({PointerEventType::Down, {6, 60}}).capture);
    CHECK(position == -1);
    CHECK(bar.OnPointerEvent({PointerEventType::Move, {6, 130}}).handled);
    CHECK(math::Abs(position - 0.60f) < 0.0001f);
    CHECK(bar.OnPointerEvent({PointerEventType::Move, {6, 280}}).handled);
    CHECK(position == 0.75f);
    CHECK(bar.OnPointerEvent({PointerEventType::Cancel, {}}).releaseCapture);
    CHECK(!bar.OnPointerEvent({PointerEventType::Move, {0, 0}}).handled);
    REQUIRE(!bar.SetState(0, -1));
    CHECK(bar.Offset() == 0.75f);
}

// 키 선택 크기는 내용 + "Button" 여백 + margin이다(23.4절 — 고정 100x24 없음, 기본 margin 0).
TEST(UiFramework_KeySelectorSizesFromContentStylePaddingAndMargin) {
    SystemAllocator allocator;
    auto selector = SharedPtr<InputKeySelector>::TryMake(allocator, allocator);
    auto content = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(selector && content);
    constexpr Vec2 ContentSize{12, 14};
    content.Value()->SetDesiredSize(ContentSize);
    REQUIRE(selector.Value()->Construct({.content = content.Value()}));
    CHECK(selector.Value()->GetMargin() == Vec4{});
    CHECK(selector.Value()->GetStyle() == DefaultButtonStyle());
    const Vec4 padding = DefaultButtonStyle().normalPadding;
    REQUIRE(selector.Value()->Prepass(1));
    CHECK(selector.Value()->GetDesiredSize() ==
          Vec2(ContentSize.x + padding.x + padding.z, ContentSize.y + padding.y + padding.w));
    constexpr Vec4 Margin{3, 1, 5, 2};
    REQUIRE(selector.Value()->SetMargin(Margin));
    REQUIRE(selector.Value()->Prepass(2));
    CHECK(selector.Value()->GetDesiredSize() ==
          Vec2(ContentSize.x + padding.x + padding.z + Margin.x + Margin.z,
               ContentSize.y + padding.y + padding.w + Margin.y + Margin.w));
    CHECK(!selector.Value()->SetMargin({-1, 0, 0, 0}));
    CHECK(selector.Value()->GetMargin() == Margin);
}

TEST(UiFramework_KeySelectorUsesHeldModifiersAndCancelsOnEscape) {
    SystemAllocator allocator;
    auto selector = SharedPtr<InputKeySelector>::TryMake(allocator, allocator);
    REQUIRE(selector);
    Application app(allocator);
    app.SetRoot(selector.Value());
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(app.SetFocus(0, selector.Value()));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Enter)));
    REQUIRE(selector.Value()->IsSelecting());
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::A)));
    CHECK(selector.Value()->SelectedKey().key == input::Key::A &&
          selector.Value()->SelectedKey().control);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Enter)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(!selector.Value()->IsSelecting() && selector.Value()->SelectedKey().key == input::Key::A);
}

TEST(UiFramework_KeySelectorCapturesDeviceButtonsAndPersistsNames) {
    SystemAllocator allocator;
    auto selector = SharedPtr<InputKeySelector>::TryMake(allocator, allocator);
    REQUIRE(selector);
    Application app(allocator);
    app.SetRoot(selector.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({110, 24}, {}), 1));
    InputAdapter adapter(app);
    using input::GamepadButton;
    using input::InputEvent;
    using input::MouseButton;

    REQUIRE(adapter.Route(InputEvent::MouseDown(MouseButton::Left, 10, 10)).Value());
    REQUIRE(adapter.Route(InputEvent::MouseUp(MouseButton::Left, 10, 10)).Value());
    REQUIRE(selector.Value()->IsSelecting());
    REQUIRE(adapter.Route(InputEvent::MouseDown(MouseButton::X1, 10, 10)).Value());
    CHECK(selector.Value()->SelectedKey().mouse == MouseButton::X1);
    REQUIRE(adapter.Route(InputEvent::MouseDown(MouseButton::Right, 10, 10)).Value());
    CHECK(selector.Value()->SelectedKey() == KeyChord{});

    REQUIRE(app.SetFocus(0, selector.Value()));
    REQUIRE(adapter.Route(InputEvent::KeyDown(input::Key::Enter)).Value());
    REQUIRE(adapter.Route(InputEvent::KeyUp(input::Key::Enter)).Value());
    input::GamepadSnapshot pad{.connected = true,
                               .buttons = 1u << static_cast<uint32>(GamepadButton::East)};
    REQUIRE(adapter.Route(InputEvent::Gamepad(0, pad)).Value());
    CHECK(selector.Value()->IsSelecting());
    selector.Value()->SetAllowGamepad(true);
    CHECK(!adapter.Route(InputEvent::Gamepad(0, pad)).Value());
    pad.buttons = 1u << static_cast<uint32>(GamepadButton::DPadRight);
    REQUIRE(adapter.Route(InputEvent::Gamepad(0, pad)).Value());
    auto chord = selector.Value()->SelectedKey();
    CHECK(chord.gamepad == GamepadButton::DPadRight && !selector.Value()->IsSelecting());
    auto loaded = KeyChord::FromInputName(chord.InputName());
    REQUIRE(loaded);
    CHECK(chord == loaded.Value());
    chord.mouse = MouseButton::Left;
    CHECK(!selector.Value()->SetSelectedKey(chord));
}

namespace {

// 캡션 Text를 원문 문맥으로 풀어 기대 글자와 견준다(Localization 8.5 LZ3k3b).
bool KeySelectorCaptionSourceIs(const Text& caption, StringView expected) noexcept {
    auto shown = ResolveText(caption, TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

} // namespace

// 캡션은 Text다: 없음 "Empty", 선택 중 "...", 고른 단축키는 KeyChordText와 같은 Text다(8.5절).
TEST(UiFramework_KeySelectorCaptionIsTheShownChordText) {
    SystemAllocator allocator;
    auto selector = SharedPtr<InputKeySelector>::TryMake(allocator, allocator);
    REQUIRE(selector);
    Application app(allocator);
    app.SetRoot(selector.Value());
    Text caption;
    int calls = 0;
    REQUIRE(selector.Value()->SetCaption(Delegate<Result<void>(const Text&)>::CreateLambda(
        [&](const Text& value) noexcept -> Result<void> {
            caption = value.Clone();
            ++calls;
            return Result<void>::Success();
        })));
    CHECK(calls == 1);
    CHECK(KeySelectorCaptionSourceIs(caption, "Empty"));

    const KeyChord chord{.key = input::Key::F9, .control = true};
    REQUIRE(selector.Value()->SetSelectedKey(chord));
    auto expected = KeyChordText(chord);
    REQUIRE(expected);
    CHECK(caption.IsIdentical(expected.Value()));
    CHECK(KeySelectorCaptionSourceIs(caption, "Ctrl+F9"));

    REQUIRE(app.SetFocus(0, selector.Value()));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Enter)));
    REQUIRE(selector.Value()->IsSelecting());
    CHECK(KeySelectorCaptionSourceIs(caption, "..."));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(!selector.Value()->IsSelecting());
    CHECK(caption.IsIdentical(expected.Value()));

    REQUIRE(selector.Value()->SetSelectedKey(KeyChord{}));
    CHECK(KeySelectorCaptionSourceIs(caption, "Empty"));
}

// 내용 없는 막대의 원하는 크기는 UE SProgressBar처럼 marquee 이미지 크기 20×12다(세로 쌓기에서
// 높이 0이 되지 않는다 — 50장 UB 첫 실측). desiredSize·여백이 더 크면 그 축은 Frame 값이다.
TEST(UiFramework_ProgressBarDesiredSizeIsAtLeastMarqueeImage) {
    SystemAllocator allocator;
    ProgressBar bar(allocator);
    // MeasureForWidth는 배치처럼 Prepass가 채운 원하는 크기를 쓴다.
    CHECK(bar.ComputeDesiredSize(1) == Vec2(20, 12));
    REQUIRE(bar.Prepass(1));
    CHECK(bar.MeasureForWidth(200) == Vec2(20, 12));
    // 정한 축은 바닥 없이 그 값이다(Sandbox 4 px·Strata 8·3 px 막대).
    bar.SetDesiredSize({0, 4});
    CHECK(bar.ComputeDesiredSize(1) == Vec2(20, 4));
    REQUIRE(bar.Prepass(1));
    CHECK(bar.MeasureForWidth(200) == Vec2(20, 4));
    bar.SetDesiredSize({150, 0});
    CHECK(bar.ComputeDesiredSize(1) == Vec2(150, 12));
    REQUIRE(bar.SetPadding({0, 10, 0, 10}));
    CHECK(bar.ComputeDesiredSize(1) == Vec2(150, 20));

    // 바닥은 스타일 marquee 이미지 크기다(UE FProgressBarStyle.MarqueeImage). 음수는 거절한다.
    REQUIRE(bar.SetPadding({}));
    ProgressBarStyle style = DefaultProgressBarStyle();
    style.marqueeImageSize = {8, 3};
    REQUIRE(bar.SetStyle(style));
    CHECK(bar.ComputeDesiredSize(1) == Vec2(150, 3));
    style.marqueeImageSize = {-1, 3};
    CHECK(bar.SetStyle(style).Error() == ErrorCode::InvalidArgument);
    CHECK(bar.GetStyle().marqueeImageSize == Vec2(8, 3));
}

TEST(UiFramework_ProgressBarDrawsSevenFillDirectionsAndRestoresCache) {
    SystemAllocator allocator;
    ProgressBar bar(allocator);
    REQUIRE(bar.Arrange(Geometry::Root({80, 40}, {})));
    REQUIRE(bar.SetValue(0.25f));
    struct FillCase {
        ProgressDirection direction;
        Vec2 size;
        Vec2 offset;
    };
    const FillCase cases[] = {{ProgressDirection::LeftToRight, {20, 40}, {0, 0}},
                              {ProgressDirection::RightToLeft, {20, 40}, {60, 0}},
                              {ProgressDirection::TopToBottom, {80, 10}, {0, 0}},
                              {ProgressDirection::BottomToTop, {80, 10}, {0, 30}},
                              {ProgressDirection::FromCenter, {20, 10}, {30, 15}},
                              {ProgressDirection::FromCenterHorizontal, {20, 40}, {30, 0}},
                              {ProgressDirection::FromCenterVertical, {80, 10}, {0, 15}}};
    for (const auto& item : cases) {
        PaintList list(allocator);
        REQUIRE(bar.SetDirection(item.direction));
        REQUIRE(bar.OnPaint(list, 1));
        REQUIRE(list.Boxes().Size() == 2);
        const auto& fill = list.Boxes()[1].geometry;
        CHECK(fill.size == item.size && fill.render.Apply({}) == item.offset);
    }

    REQUIRE(bar.SetValue(0));
    bar.SetMarquee(true);
    CHECK(bar.IsVolatile());
    bar.SetForceVolatile(true);
    bar.SetMarquee(false);
    CHECK(bar.IsVolatile());
    bar.SetForceVolatile(false);
    CHECK(!bar.IsVolatile() && bar.GetValue() == 0);
}

TEST(UiFramework_VerticalSliderUsesTheSameTrackForPickingAndPaint) {
    SystemAllocator allocator;
    Slider slider(allocator);
    REQUIRE(slider.SetRange(-2, 6));
    REQUIRE(slider.SetStep(2));
    slider.SetVertical(true);
    slider.SetSnapToStep(true);
    // 길이 96, 손잡이 폭 8, 들여쓰기: 값 위치 = 8 + 비율 x 80(UE SSlider 81-92·439-445행).
    REQUIRE(slider.Arrange(Geometry::Root({12, 96}, {})));
    // 아래에서 48(위에서 48) = 비율 0.5 = 값 2. 단계 2로 맞춘다.
    CHECK(slider.OnPointerEvent({PointerEventType::Down, {6, 48}}).capture);
    CHECK(slider.GetValue() == 2);
    // 위 끝 근처(아래에서 92)는 범위 밖이라 최대값이다.
    CHECK(slider.OnPointerEvent({PointerEventType::Up, {6, 4}}).releaseCapture);
    CHECK(slider.GetValue() == 6);
    CHECK(slider.SendKey(0, input::InputEvent::KeyDown(input::Key::Down)).IsHandled());
    CHECK(slider.GetValue() == 4);
    PaintList list(allocator);
    REQUIRE(slider.OnPaint(list, 0));
    // 막대와 손잡이다(기본 슬라이더에는 채움이 없다).
    REQUIRE(list.Boxes().Size() == 2);
    const auto& handle = list.Boxes()[1].geometry;
    CHECK(handle.size == Vec2(8, 8));
    // 값 4 = 비율 0.75 → 아래에서 8 + 60 = 68, 위에서 28이 손잡이 가운데다.
    CHECK(handle.render.Apply({4, 4}) == Vec2(6, 28));
}

// 초점을 끈 슬라이더를 누르면 값은 바뀌고 앞의 초점은 그대로다.
TEST(UiFramework_SliderCanRefuseKeyboardFocus) {
    SystemAllocator allocator;
    Application app(allocator);
    auto made = SharedPtr<Slider>::TryMake(allocator, allocator);
    REQUIRE(made);
    const SharedPtr<Slider> slider = made.Value();
    CHECK(slider->SupportsKeyboardFocus());
    slider->SetFocusable(false);
    CHECK(!slider->SupportsKeyboardFocus());
    app.SetRoot(slider);
    const Geometry window = Geometry::Root({96, 12}, {});
    REQUIRE(app.UpdatePaintCache(window, 1));
    const auto click = [&app](Vec2 at) noexcept {
        return app.RoutePointer({PointerEventType::Down, at}) &&
               app.RoutePointer({PointerEventType::Up, at});
    };
    // 길이 96: 값 위치 = 8 + 비율 x 80. 48이 가운데다.
    REQUIRE(click({48, 6}));
    CHECK(slider->GetValue() == 0.5f && app.GetFocus(0).Get() != slider.Get());

    slider->SetFocusable(true);
    REQUIRE(app.UpdatePaintCache(window, 1) && click({48, 6}));
    CHECK(app.GetFocus(0).Get() == slider.Get());
}

} // namespace rocks::ui
