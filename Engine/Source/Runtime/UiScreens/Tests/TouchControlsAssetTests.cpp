#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiScreens/Screen.h>
#include <UiScreens/TouchControlsAsset.generated.h>
#include <UiScreens/TouchControlsAsset.h>

namespace rocks::ui {

namespace {

// 터치 조작 에셋 하나를 가진 시험 장면이다.
struct TouchControlsScene {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration modules{types, allocator};
    bool registered = RegisterScreenTypes(modules).IsOk();
    ObjectRegistry objects{allocator, types, {0x544341, 1}};
    ObjectAccessContext access = objects.OwnerAccess();
    RootRef<TouchControlsAsset> asset;

    bool Start() noexcept {
        if (!registered) {
            return false;
        }

        auto made =
            objects.NewObject<TouchControlsAsset>(access, GeneratedType<TouchControlsAsset>::Id());
        if (!made) {
            return false;
        }

        asset = Move(made.Value());
        return true;
    }

    TouchControlsAsset& Asset() noexcept {
        return *objects.Resolve<TouchControlsAsset>(access, asset.Handle()).Value().Get().Value();
    }

    // 닿을 수 있는 컨트롤 하나를 더하고 키 이름을 넣는다. 없으면 null이다. 원소 추가는 owner
    // Borrow를 쥔 채 한다(StructRefArray 계약).
    TouchControl* Add(const char* mainKey, const char* altKey) noexcept {
        auto borrow = objects.Resolve<TouchControlsAsset>(access, asset.Handle());
        if (!borrow) {
            return nullptr;
        }

        TouchControlsAsset& owner = *borrow.Value().Get().Value();
        auto index = objects.AddElement(access, asset.Handle(), owner.controls);
        if (!index) {
            return nullptr;
        }

        TouchControl& control = owner.controls[index.Value()];
        control.visualSize = Vec2{100.0f, 100.0f};
        control.interactionSize = Vec2{200.0f, 200.0f};
        const bool named = control.mainKey.TryAssign(mainKey) && control.altKey.TryAssign(altKey);
        return named ? &control : nullptr;
    }
};

bool TouchControlsHas(const Array<TouchControlsDiagnostic>& found, TouchControlsDiagnosticKind kind,
                      uint32 control, bool altKey) noexcept {
    for (const TouchControlsDiagnostic& diagnostic : found) {
        if (diagnostic.kind == kind && diagnostic.control == control &&
            diagnostic.altKey == altKey) {
            return true;
        }
    }

    return false;
}

} // namespace

// 기본값은 UE UTouchInterface와 같고, 설정 값은 그대로 옮긴다.
TEST(UiScreens_TouchControlsSettings) {
    TouchControlsScene scene;
    ObjectAccessScope scope(scene.access);
    REQUIRE(scene.Start());
    TouchControlsAsset& asset = scene.Asset();
    VirtualJoystickSettings settings = asset.JoystickSettings();
    CHECK(settings.activeOpacity == 1.0f && settings.inactiveOpacity == 0.1f);
    CHECK(settings.timeUntilDeactiveMs == 500.0f && settings.timeUntilResetMs == 2000.0f);
    CHECK(settings.activationDelayMs == 0.0f && settings.startupDelayMs == 0.0f);
    CHECK(!settings.preventRecenter);
    asset.activeOpacity = 0.9f;
    asset.inactiveOpacity = 0.2f;
    asset.timeUntilDeactiveMs = 1.0f;
    asset.timeUntilResetMs = 2.0f;
    asset.activationDelayMs = 3.0f;
    asset.startupDelayMs = 4.0f;
    asset.preventRecenter = true;
    settings = asset.JoystickSettings();
    CHECK(settings.activeOpacity == 0.9f && settings.inactiveOpacity == 0.2f);
    CHECK(settings.timeUntilDeactiveMs == 1.0f && settings.timeUntilResetMs == 2.0f);
    CHECK(settings.activationDelayMs == 3.0f && settings.startupDelayMs == 4.0f);
    CHECK(settings.preventRecenter);
}

// 컨트롤 변환: 빈 키는 첫 컨트롤이 왼쪽 스틱, 나머지가 오른쪽 스틱이다. 버튼은 altKey가 없고, 쓸 수
// 없는 키는 None이다.
TEST(UiScreens_TouchControlsBuildControls) {
    TouchControlsScene scene;
    ObjectAccessScope scope(scene.access);
    REQUIRE(scene.Start());
    TouchControl* first = scene.Add("", "");
    REQUIRE(first != nullptr);
    first->center = Vec2{0.1f, -0.2f};
    first->thumbSize = Vec2{40.0f, 41.0f};
    first->inputScale = Vec2{2.0f, 3.0f};
    REQUIRE(scene.Add("", "") != nullptr);
    TouchControl* button = scene.Add("Gamepad_FaceButton_Bottom", "Gamepad_LeftY");
    REQUIRE(button != nullptr);
    button->treatAsButton = true;
    REQUIRE(scene.Add("W", "NoSuchKey") != nullptr);
    REQUIRE(scene.Add("Gesture_Pinch", "Gamepad_RightTriggerAxis") != nullptr);

    Array<VirtualJoystickControl> built(scene.allocator);
    REQUIRE(scene.Asset().BuildControls(built));
    REQUIRE(built.Size() == 5);
    using input::GamepadAxisKey;
    using input::InputKey;
    CHECK(built[0].mainKey == InputKey::FromGamepadAxis(GamepadAxisKey::LeftX));
    CHECK(built[0].altKey == InputKey::FromGamepadAxis(GamepadAxisKey::LeftY));
    CHECK(built[0].center == Vec2(0.1f, -0.2f) && built[0].visualSize == Vec2(100.0f, 100.0f));
    CHECK(built[0].thumbSize == Vec2(40.0f, 41.0f));
    CHECK(built[0].interactionSize == Vec2(200.0f, 200.0f));
    CHECK(built[0].inputScale == Vec2(2.0f, 3.0f) && !built[0].treatAsButton);
    CHECK(built[1].mainKey == InputKey::FromGamepadAxis(GamepadAxisKey::RightX));
    CHECK(built[1].altKey == InputKey::FromGamepadAxis(GamepadAxisKey::RightY));
    CHECK(built[2].treatAsButton);
    CHECK(built[2].mainKey == InputKey::FromGamepadButton(input::GamepadButton::South));
    CHECK(built[2].altKey == InputKey{});
    CHECK(built[3].mainKey == InputKey::FromKey(input::Key::W) && built[3].altKey == InputKey{});
    CHECK(built[4].mainKey == InputKey{});
    CHECK(built[4].altKey == InputKey::FromGamepadAxis(GamepadAxisKey::RightTrigger));

    // 0인 배율은 1이다. 한 축만 0이면 그대로다. 키 없는 버튼은 아무것도 보내지 않는다.
    scene.Asset().controls[0].inputScale = Vec2{};
    scene.Asset().controls[1].inputScale = Vec2{0.0f, 2.0f};
    REQUIRE(scene.Asset().controls[2].mainKey.TryAssign(""));
    REQUIRE(scene.Asset().BuildControls(built));
    CHECK(built[0].inputScale == Vec2(1.0f, 1.0f) && built[1].inputScale == Vec2(0.0f, 2.0f));
    CHECK(built[2].treatAsButton && built[2].mainKey == InputKey{});

    // 할당 실패면 out이 그대로다.
    test::NFailAllocator failing(scene.allocator);
    Array<VirtualJoystickControl> kept(failing);
    REQUIRE(kept.TryPushBack(VirtualJoystickControl{}));
    failing.FailOnAttempt(1);
    CHECK(scene.Asset().BuildControls(kept).Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(kept.Size() == 1);
}

// 진단: 모르는 이름, 보낼 수 없는 종류(마우스·터치·제스처·2D 스틱), 버튼의 altKey, 닿을 수 없는
// 컨트롤, 값이 늘 0인 스틱, 키 없는 버튼. 올바른 컨트롤은 진단이 없다.
TEST(UiScreens_TouchControlsDiagnose) {
    TouchControlsScene scene;
    ObjectAccessScope scope(scene.access);
    REQUIRE(scene.Start());
    REQUIRE(scene.Add("", "") != nullptr);
    REQUIRE(scene.Add("SpaceBar", "Gamepad_LeftTriggerAxis") != nullptr);
    Array<TouchControlsDiagnostic> found(scene.allocator);
    REQUIRE(scene.Asset().Diagnose(found));
    CHECK(found.IsEmpty());

    REQUIRE(scene.Add("NoSuchKey", "Mouse2D") != nullptr);
    REQUIRE(scene.Add("Touch1", "Gesture_Flick") != nullptr);
    REQUIRE(scene.Add("Gamepad_Left2D", "LeftMouseButton") != nullptr);
    TouchControl* button = scene.Add("Gamepad_FaceButton_Bottom", "NoSuchKey");
    REQUIRE(button != nullptr);
    button->treatAsButton = true;
    // 버튼은 배경이 없어도 된다(값이 자리에서 나오지 않는다).
    button->visualSize = Vec2{};
    TouchControl* empty = scene.Add("", "");
    REQUIRE(empty != nullptr);
    empty->visualSize = Vec2{100.0f, 0.0f};
    empty->interactionSize = Vec2{0.0f, 100.0f};
    TouchControl* unnamed = scene.Add("", "");
    REQUIRE(unnamed != nullptr);
    unnamed->treatAsButton = true;
    REQUIRE(scene.Asset().Diagnose(found));
    using Kind = TouchControlsDiagnosticKind;
    CHECK(TouchControlsHas(found, Kind::UnknownKey, 2, false));
    CHECK(TouchControlsHas(found, Kind::UnsupportedKey, 2, true));
    CHECK(TouchControlsHas(found, Kind::UnsupportedKey, 3, false));
    CHECK(TouchControlsHas(found, Kind::UnsupportedKey, 3, true));
    CHECK(TouchControlsHas(found, Kind::UnsupportedKey, 4, false));
    CHECK(TouchControlsHas(found, Kind::UnsupportedKey, 4, true));
    CHECK(TouchControlsHas(found, Kind::UnusedAltKey, 5, true));
    CHECK(TouchControlsHas(found, Kind::NoInteractionArea, 6, false));
    CHECK(TouchControlsHas(found, Kind::NoStickRange, 6, false));
    CHECK(TouchControlsHas(found, Kind::ButtonWithoutKey, 7, false));
    CHECK(found.Size() == 10);
}

} // namespace rocks::ui
