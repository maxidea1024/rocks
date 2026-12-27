#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Input/InputTypes.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiScreens/VirtualJoystickElement.h>

// 화면 터치 조작 Element의 시험이다(Docs/Design/TouchInput.ko.md 5.3절). 화면은 1024 × 512라 길이
// 배율이 1이다. 아래에 화면을 채우는 대상을 깔아 어디까지 지나가는지 본다.
namespace rocks::ui {

namespace {

constexpr Vec2 JoystickViewSize{1024.0f, 512.0f};
constexpr Vec2 JoystickStickCenter{200.0f, 300.0f};
constexpr Vec2 JoystickButtonCenter{800.0f, 300.0f};
constexpr Vec2 JoystickNowhere{500.0f, 60.0f};

bool JoystickViewNear(Vec2 actual, Vec2 expected) noexcept {
    constexpr float Tolerance = 1.0e-3f;
    return math::Abs(actual.x - expected.x) < Tolerance &&
           math::Abs(actual.y - expected.y) < Tolerance;
}

// 받은 누름을 세고 처리하는 바탕이다.
class JoystickBackdrop final : public Element {
    ROCKS_UI_ELEMENT(JoystickBackdrop, Element)

public:
    explicit JoystickBackdrop(Allocator& allocator) noexcept : Element(allocator) {
    }

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        PointerReply reply;
        reply.handled = event.type == PointerEventType::Down;
        presses += reply.handled ? 1 : 0;
        return reply;
    }

    uint32 presses = 0;
};

struct JoystickView {
    bool Start(const VirtualJoystickSettings& settings) noexcept {
        app.SetClock(clock.Function());
        auto madeRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto madeBackdrop = SharedPtr<JoystickBackdrop>::TryMake(allocator, allocator);
        auto madeJoystick = SharedPtr<VirtualJoystickElement>::TryMake(allocator, allocator);
        if (!madeRoot || !madeBackdrop || !madeJoystick) {
            return false;
        }

        root = madeRoot.Value();
        backdrop = madeBackdrop.Value();
        joystick = madeJoystick.Value();
        VirtualJoystickControl controls[2];
        controls[0].center = JoystickStickCenter;
        controls[0].visualSize = Vec2{100.0f, 100.0f};
        controls[0].thumbSize = Vec2{20.0f, 20.0f};
        controls[0].interactionSize = Vec2{200.0f, 200.0f};
        controls[0].mainKey = input::InputKey::FromGamepadAxis(input::GamepadAxisKey::LeftX);
        controls[0].altKey = input::InputKey::FromGamepadAxis(input::GamepadAxisKey::LeftY);
        controls[1] = controls[0];
        controls[1].center = JoystickButtonCenter;
        controls[1].treatAsButton = true;
        controls[1].mainKey = input::InputKey::FromGamepadButton(input::GamepadButton::South);
        // 첫 컨트롤만 그림이 있다. 텍스처는 읽지 않아도 된다(자리만 본다).
        const VirtualJoystickImages images[] = {
            {UiAssetKey{Guid{0x4a, 1}}, UiAssetKey{Guid{0x4a, 2}}}};
        if (!joystick->SetControls(Span<const VirtualJoystickControl>(controls, 2),
                                   Span<const VirtualJoystickImages>(images, 1), settings) ||
            !root->TryAddChild(backdrop) || !root->TryAddChild(joystick)) {
            return false;
        }

        app.SetRoot(root);
        return Paint();
    }

    bool Paint() noexcept {
        return app.UpdatePaintCache(Geometry::Root(JoystickViewSize, {}), 1.0f).IsOk();
    }

    bool Send(PointerEventType type, Vec2 position, uint32 pointer,
              PointerSource source = PointerSource::Touch) noexcept {
        PointerEvent event{type, position, pointer, 0, source};
        auto routed = app.RoutePointer(event);
        return routed && routed.Value();
    }

    bool Pressed() noexcept {
        return joystick->TakeOutput().gamepad.buttons != 0;
    }

    float LeftX() noexcept {
        return joystick->TakeOutput().gamepad.axes[static_cast<uint32>(input::GamepadAxis::LeftX)];
    }

    SystemAllocator allocator;
    ManualClock clock;
    SharedPtr<Overlay> root;
    SharedPtr<JoystickBackdrop> backdrop;
    SharedPtr<VirtualJoystickElement> joystick;
    // 마지막 멤버라 먼저 파괴된다.
    Application app{allocator};
};

} // namespace

// 그리는 자리: 배경·엄지 그림과 상호작용 상자 순서의 자식이고, 그림 없는 컨트롤은 상자만 있다.
// 누르면 배경이 손가락으로 옮고 상자는 그대로다.
TEST(UiScreens_JoystickElementArrangesParts) {
    JoystickView view;
    REQUIRE(view.Start(VirtualJoystickSettings{}));
    VirtualJoystickElement& joystick = *view.joystick;
    REQUIRE(joystick.ChildCount() == 4);
    const auto corner = [&joystick](usize child) noexcept {
        return joystick.ChildAt(child)->GetGeometry().render.Apply(Vec2{});
    };
    CHECK(JoystickViewNear(corner(0), Vec2{150.0f, 250.0f}));
    CHECK(JoystickViewNear(joystick.ChildAt(0)->GetGeometry().size, Vec2{100.0f, 100.0f}));
    CHECK(JoystickViewNear(corner(1), Vec2{190.0f, 290.0f}));
    CHECK(JoystickViewNear(joystick.ChildAt(1)->GetGeometry().size, Vec2{20.0f, 20.0f}));
    CHECK(JoystickViewNear(corner(2), Vec2{100.0f, 200.0f}));
    CHECK(JoystickViewNear(corner(3), Vec2{700.0f, 200.0f}));

    REQUIRE(view.Send(PointerEventType::Down, Vec2{230.0f, 320.0f}, 0));
    REQUIRE(view.Send(PointerEventType::Move, Vec2{255.0f, 320.0f}, 0));
    REQUIRE(view.Paint());
    CHECK(JoystickViewNear(corner(0), Vec2{180.0f, 270.0f}));
    CHECK(JoystickViewNear(corner(1), Vec2{245.0f, 310.0f}));
    CHECK(JoystickViewNear(corner(2), Vec2{100.0f, 200.0f}));
    CHECK(joystick.GetRenderOpacity() == 1.0f);
    // 자식은 SetControls만 만든다.
    CHECK(joystick.TryAddChild(view.backdrop).Error() == ErrorCode::Unsupported);
}

// 상자 안의 손가락은 조작이 되고 아래로 가지 않는다. 상자 밖은 아래로 지나간다. 잡은 손가락은 상자
// 밖으로 나가도 이어지고, 손가락마다 따로다.
TEST(UiScreens_JoystickElementTakesTouches) {
    JoystickView view;
    REQUIRE(view.Start(VirtualJoystickSettings{}));
    CHECK(view.Send(PointerEventType::Down, JoystickNowhere, 0));
    CHECK(view.backdrop->presses == 1);
    CHECK(!view.joystick->TakeOutput().gamepad.connected);
    (void)view.Send(PointerEventType::Up, JoystickNowhere, 0);

    CHECK(view.Send(PointerEventType::Down, JoystickStickCenter, 1));
    CHECK(view.Send(PointerEventType::Down, JoystickButtonCenter, 2));
    CHECK(view.Send(PointerEventType::Move, Vec2{600.0f, 300.0f}, 1));
    CHECK(view.backdrop->presses == 1);
    VirtualJoystickOutput output = view.joystick->TakeOutput();
    CHECK(output.gamepad.buttons != 0);
    CHECK(math::Abs(output.gamepad.axes[static_cast<uint32>(input::GamepadAxis::LeftX)] - 1.0f) <
          1.0e-4f);
    CHECK(view.Send(PointerEventType::Up, Vec2{600.0f, 300.0f}, 1));
    output = view.joystick->TakeOutput();
    CHECK(output.virtualAxes == 0 && output.gamepad.buttons != 0);
    CHECK(view.Send(PointerEventType::Cancel, JoystickButtonCenter, 2));
    CHECK(!view.Pressed());

    // capture를 잃으면 취소다.
    CHECK(view.Send(PointerEventType::Down, JoystickButtonCenter, 2));
    CHECK(view.Pressed());
    view.app.ReleasePointerCaptures(*view.joystick);
    CHECK(!view.Pressed() && !view.joystick->State().IsHolding(2));
}

// 마우스는 지나보낸다. 마우스를 터치로 쓰면 왼쪽 단추만 손가락 하나로 받고, 끄면 놓는다.
TEST(UiScreens_JoystickElementMouseActsAsTouch) {
    JoystickView view;
    REQUIRE(view.Start(VirtualJoystickSettings{}));
    constexpr PointerSource Mouse = PointerSource::Mouse;
    CHECK(!view.Send(PointerEventType::Down, JoystickButtonCenter, 0, Mouse));
    CHECK(!view.Pressed());
    (void)view.Send(PointerEventType::Up, JoystickButtonCenter, 0, Mouse);

    view.joystick->SetMouseActsAsTouch(true);
    CHECK(view.Send(PointerEventType::Down, JoystickStickCenter, 0, Mouse));
    CHECK(view.Send(PointerEventType::Move, Vec2{225.0f, 300.0f}, 0, Mouse));
    CHECK(math::Abs(view.LeftX() - 0.5f) < 1.0e-4f);
    CHECK(view.Send(PointerEventType::Up, Vec2{225.0f, 300.0f}, 0, Mouse));
    CHECK(view.LeftX() == 0.0f);

    PointerEvent right{PointerEventType::Down, JoystickButtonCenter, 0, 0, Mouse};
    right.button = input::MouseButton::Right;
    auto routed = view.app.RoutePointer(right);
    CHECK(routed && !routed.Value() && !view.Pressed());
    right.type = PointerEventType::Up;
    CHECK(view.app.RoutePointer(right));

    CHECK(view.Send(PointerEventType::Down, JoystickButtonCenter, 0, Mouse));
    CHECK(view.Pressed());
    view.joystick->SetMouseActsAsTouch(false);
    CHECK(!view.Pressed());
}

// 숨기면 놓고 손가락이 아래로 간다. 다시 보이면 불투명도가 목표값에서 시작한다. 시간은 Advance만
// 흘린다.
TEST(UiScreens_JoystickElementHides) {
    VirtualJoystickSettings settings;
    settings.timeUntilDeactiveMs = 0.0f;
    JoystickView view;
    REQUIRE(view.Start(settings));
    CHECK(view.Send(PointerEventType::Down, JoystickButtonCenter, 0));
    CHECK(view.Pressed());
    view.joystick->SetShown(false);
    REQUIRE(view.Paint());
    CHECK(!view.Pressed() && !view.joystick->IsShown());
    (void)view.Send(PointerEventType::Up, JoystickButtonCenter, 0);
    CHECK(view.Send(PointerEventType::Down, JoystickButtonCenter, 0));
    CHECK(view.backdrop->presses == 1 && !view.Pressed());
    (void)view.Send(PointerEventType::Up, JoystickButtonCenter, 0);

    view.joystick->SetShown(true);
    REQUIRE(view.Paint());
    CHECK(view.Send(PointerEventType::Down, JoystickButtonCenter, 0));
    CHECK(view.joystick->GetRenderOpacity() == 1.0f && view.backdrop->presses == 1);
    CHECK(view.Send(PointerEventType::Up, JoystickButtonCenter, 0));
    // 세기 시작, 조작 끝, 내려가기 순서다. 1초면 쉬는 값에 닿는다.
    for (uint32 frame = 0; frame < 3; ++frame) {
        view.joystick->Advance(1.0f);
    }

    CHECK(math::Abs(view.joystick->GetRenderOpacity() - 0.1f) < 1.0e-4f);
}

// 시작 지연 중인 손가락은 처리하지 않았다고 답해 아래로도 간다. 상자 밖으로 나가도 이어지고, 지연이
// 지나면 조작이 된다.
TEST(UiScreens_JoystickElementActivationDelay) {
    VirtualJoystickSettings settings;
    settings.activationDelayMs = 100.0f;
    JoystickView view;
    REQUIRE(view.Start(settings));
    CHECK(!view.Send(PointerEventType::Down, JoystickStickCenter, 0));
    CHECK(view.joystick->State().IsHolding(0));
    CHECK(!view.Send(PointerEventType::Move, JoystickNowhere, 0));
    view.joystick->Advance(1.0f);
    CHECK(view.joystick->TakeOutput().gamepad.connected);
    CHECK(view.Send(PointerEventType::Move, Vec2{225.0f, 300.0f}, 0));
    CHECK(math::Abs(view.LeftX() - 0.5f) < 1.0e-4f);
    CHECK(view.Send(PointerEventType::Up, JoystickNowhere, 0));
    CHECK(!view.joystick->State().IsHolding(0));
}

// 교체는 앞 자식을 떼고 잡은 것을 놓는다. 실패하면 앞 컨트롤이 그대로다.
TEST(UiScreens_JoystickElementSwapsControls) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    auto made = SharedPtr<VirtualJoystickElement>::TryMake(failing, failing);
    REQUIRE(made);
    VirtualJoystickElement& joystick = *made.Value();
    VirtualJoystickControl controls[2];
    const VirtualJoystickImages images[] = {{UiAssetKey{Guid{0x4a, 1}}, {}},
                                            {UiAssetKey{Guid{0x4a, 2}}, {}}};
    const Span<const VirtualJoystickControl> both(controls, 2);
    const Span<const VirtualJoystickImages> pictures(images, 2);
    CHECK(joystick
              .SetControls(Span<const VirtualJoystickControl>(controls, 1), pictures,
                           VirtualJoystickSettings{})
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(joystick.SetControls(Span<const VirtualJoystickControl>(controls, 1), {},
                                 VirtualJoystickSettings{}));
    CHECK(joystick.ChildCount() == 1);

    // 어느 할당이 실패해도 앞 컨트롤과 자식이 남는다. 끝내 성공할 때까지 하나씩 뒤로 민다.
    constexpr uint32 AttemptLimit = 256;
    uint32 attempt = 1;
    for (; attempt < AttemptLimit; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto swapped = joystick.SetControls(both, pictures, VirtualJoystickSettings{});
        failing.DisableFailure();
        if (swapped) {
            break;
        }

        CHECK(swapped.Error() == ErrorCode::OutOfMemory);
        REQUIRE(joystick.ChildCount() == 1 && joystick.State().ControlCount() == 1);
    }

    CHECK(attempt > 1 && attempt < AttemptLimit);
    CHECK(joystick.ChildCount() == 4 && joystick.State().ControlCount() == 2);
}

} // namespace rocks::ui
