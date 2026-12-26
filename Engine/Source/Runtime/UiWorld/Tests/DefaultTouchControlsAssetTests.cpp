// 엔진 기본 터치 조작 에셋 시험(Docs/Design/TouchInput.ko.md 5.3절 TI6c): 저장소 패키지 셋의 값과
// 그림, 늘 쿠킹하는 목록, 설정의 기본 경로가 서로 맞는지 본다.
#include "../Private/PlayerTouchControlsCVars.h"

#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <UiScreens/Screen.h>
#include <UiScreens/TouchControlsAsset.generated.h>
#include <UiScreens/TouchControlsAsset.h>

namespace rocks::test::default_touch_controls_tests_file {

namespace {

constexpr AssetId DefaultControlsId{Guid{0xec398a6f7e4a4be9ull, 0xbe53302966dfcf3dull}};
constexpr AssetId StickBackgroundId{Guid{0xa7287eff84994450ull, 0x993a032280f66032ull}};
constexpr AssetId StickThumbId{Guid{0x1ea4919e44c24564ull, 0xbb813b4e71645a2bull}};

// 읽은 패키지의 대표 에셋이다. 없으면 null이다.
template <class T>
T* DefaultTouchRepresentative(ObjectRegistry& registry, ObjectHandle package) noexcept {
    auto found = registry.FindObject(registry.OwnerAccess(), package, StringView());
    return found ? asset_test::Pointer<T>(registry, found.Value()) : nullptr;
}

} // namespace

TEST(UiWorld_DefaultTouchControlsEngineAsset) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterTextureTypes(env.modules) &&
            ui::RegisterScreenTypes(env.modules));
    Array<uint8> files[3] = {Array<uint8>(env.allocator), Array<uint8>(env.allocator),
                             Array<uint8>(env.allocator)};
    REQUIRE(asset_test::ReadEngineFile("Content/Input/DefaultTouchControls.rasset", env.allocator,
                                       files[0]));
    REQUIRE(asset_test::ReadEngineFile("Content/Input/TouchStickBackground.rasset", env.allocator,
                                       files[1]));
    REQUIRE(asset_test::ReadEngineFile("Content/Input/TouchStickThumb.rasset", env.allocator,
                                       files[2]));
    RootRef<Object> roots[3];
    ObjectHandle packages[3];
    ObjectRegistry& target = *env.target;
    REQUIRE(asset_test::LoadAll(env, target, files, PackageKind::Editor, nullptr, roots, packages));

    const auto* controls = DefaultTouchRepresentative<ui::TouchControlsAsset>(target, packages[0]);
    const auto* background = DefaultTouchRepresentative<Texture2D>(target, packages[1]);
    const auto* thumb = DefaultTouchRepresentative<Texture2D>(target, packages[2]);
    REQUIRE(controls != nullptr && background != nullptr && thumb != nullptr);
    CHECK(controls->Id() == DefaultControlsId);
    CHECK(background->Id() == StickBackgroundId && thumb->Id() == StickThumbId);
    CHECK(background->lodGroup == TextureGroup::UI && thumb->lodGroup == TextureGroup::UI);

    // 스틱 둘이고 그림은 위 텍스처다. 나머지 설정은 에셋의 기본값이다.
    REQUIRE(controls->controls.Size() == 2);
    for (usize index = 0; index < controls->controls.Size(); ++index) {
        const ui::TouchControl& control = controls->controls[index];
        CHECK(asset_test::Pointer<Texture2D>(target, control.backgroundImage.Handle()) ==
              background);
        CHECK(asset_test::Pointer<Texture2D>(target, control.thumbImage.Handle()) == thumb);
        CHECK(control.mainKey.IsEmpty() && control.altKey.IsEmpty());
    }

    const ui::VirtualJoystickSettings settings = controls->JoystickSettings();
    const ui::VirtualJoystickSettings defaults;
    CHECK(settings.activeOpacity == defaults.activeOpacity &&
          settings.inactiveOpacity == defaults.inactiveOpacity);
    CHECK(settings.timeUntilDeactiveMs == defaults.timeUntilDeactiveMs &&
          settings.timeUntilResetMs == defaults.timeUntilResetMs);
    CHECK(settings.activationDelayMs == defaults.activationDelayMs &&
          settings.startupDelayMs == defaults.startupDelayMs && !settings.preventRecenter);

    Array<ui::VirtualJoystickControl> built(env.allocator);
    REQUIRE(controls->BuildControls(built));
    REQUIRE(built.Size() == 2);
    using input::GamepadAxisKey;
    using input::InputKey;
    CHECK(built[0].mainKey == InputKey::FromGamepadAxis(GamepadAxisKey::LeftX));
    CHECK(built[0].altKey == InputKey::FromGamepadAxis(GamepadAxisKey::LeftY));
    CHECK(built[1].mainKey == InputKey::FromGamepadAxis(GamepadAxisKey::RightX));
    CHECK(built[1].altKey == InputKey::FromGamepadAxis(GamepadAxisKey::RightY));
    CHECK(built[0].center == Vec2(170.0f, -150.0f) && built[1].center == Vec2(-170.0f, -150.0f));
    for (const ui::VirtualJoystickControl& control : built) {
        CHECK(!control.treatAsButton && control.inputScale == Vec2(1.0f, 1.0f));
        CHECK(control.visualSize == Vec2(200.0f, 200.0f));
        CHECK(control.thumbSize == Vec2(90.0f, 90.0f));
        CHECK(control.interactionSize == Vec2(300.0f, 300.0f));
    }

    Array<ui::TouchControlsDiagnostic> problems(env.allocator);
    REQUIRE(controls->Diagnose(problems));
    CHECK(problems.IsEmpty());
}

// 설정의 기본 경로와 에셋 id가 늘 쿠킹하는 목록에 있다(없으면 터치 기기에서 조작이 뜨지 않는다).
TEST(UiWorld_DefaultTouchControlsAreAlwaysCooked) {
    SystemAllocator allocator;
    Array<uint8> content(allocator);
    REQUIRE(asset_test::ReadEngineFile("Config/EngineContent.json5", allocator, content));
    const StringView text(reinterpret_cast<const char*>(content.Data()), content.Size());
    CHECK(text.Contains(EngineDefaultTouchControlsPath));
    CHECK(text.Contains("ec398a6f-7e4a-4be9-be53-302966dfcf3d"));
}

} // namespace rocks::test::default_touch_controls_tests_file
