#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <UiScreens/ScreenInputDevice.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 플랫폼 입력 아이콘·장치 설정이다(UE UCommonInputPlatformSettings — Docs/Design/UiToolkit 51.7절
// UG3a 2항). Game branch의 InputIcons 절이고, 플랫폼마다 다른 값은 Config 플랫폼
// 층(`<Project>/Config/<Platform>/Game.json5`)으로 준다. UiWorld 모듈의 RegisterSettings가
// 등록하고, PlayerScreenUi(장치 상태)와 InputIconSubsystem(아이콘 자료)이 읽는다. 설정 struct는
// 강한 참조를 담지 못해 아이콘 자료는 패키지 경로다(MapsSettings와 같다).
//
// 사용 예(Game.json5):
//   { "InputIcons": { "defaultDevice": "Gamepad", "supportsKeyboardMouse": false,
//                     "iconSets": ["/Game/UI/Icons/PadIcons"] } }
ROCKS_STRUCT(Settings(Branch = "Game", Section = "InputIcons"), DisplayName = "Input Icons",
             Help = "Default input device and the button icon sets of the platform.")
struct InputIconSettings {
    ROCKS_GENERATED_BODY()

    explicit InputIconSettings(Allocator& allocator) noexcept
        : defaultGamepadName(allocator), iconSets(allocator) {
    }

    // defaultGamepadName이 비었을 때의 이름이다(UE FCommonInputDefaults::GamepadGeneric — 설정
    // 기본값 문자열은 할당이 필요해 빈 값으로 두고 읽는 쪽이 이 이름으로 본다).
    static constexpr StringView GenericGamepad = "Generic";

    // 시작 패드 이름이다(비었으면 GenericGamepad).
    StringView StartGamepadName() const noexcept {
        return defaultGamepadName.IsEmpty() ? GenericGamepad : defaultGamepadName.View();
    }

    // 시작 장치이고, 지금 장치가 지원 밖이 되면 옮겨 가는 장치다(UE DefaultInputType).
    ROCKS_PROPERTY(Edit, Category = "Default", DisplayName = "Default Input Type")
    ui::ScreenInputDevice defaultDevice = ui::ScreenInputDevice::KeyboardMouse;
    // 지원 장치다(UE bSupportsMouseAndKeyboard·bSupportsTouch·bSupportsGamepad). release가 아닌
    // 빌드는 Touch를 늘 지원으로 본다(개발 중 터치 시뮬레이션).
    ROCKS_PROPERTY(Edit, Category = "Default", DisplayName = "Supports Mouse And Keyboard")
    bool supportsKeyboardMouse = true;
    ROCKS_PROPERTY(Edit, Category = "Default") bool supportsTouch = false;
    ROCKS_PROPERTY(Edit, Category = "Default") bool supportsGamepad = true;
    // 시작 패드 종류 이름이다(UE DefaultGamepadName — 아이콘 자료의 gamepadName과 ASCII 대소문자를
    // 무시해 맞춘다). 비어 있으면 "Generic"이다(StartGamepadName).
    ROCKS_PROPERTY(Edit, Category = "Default", DisplayName = "Default Gamepad Name")
    String defaultGamepadName;
    // 실행 중 패드 종류를 바꿀 수 있는지다(UE bCanChangeGamepadType — 거짓이면
    // PlayerScreenUi::SetGamepadName이 Unsupported).
    ROCKS_PROPERTY(Edit, Category = "Default") bool canChangeGamepadType = true;
    // 아이콘 자료 패키지 경로다(`/Game/...` — UE ControllerData). 앞 자료가 먼저 맞는다.
    ROCKS_PROPERTY(Edit, Category = "Default", DisplayName = "Controller Data")
    Array<String> iconSets;
};

// InputIconSettings와 CVar `ui.input.show_keys`·`ui.action_bar.ignore_opt_out`(PlayerScreenUi —
// 51.7절 "UG3b2 구현 세부" 6항)을 설정 문맥에 등록한다(UiWorld 모듈의
// RegisterSettings가 부른다 — 시험은 직접 부른다). 오류: 문맥 등록 오류(봉인 뒤 등·중복).
ROCKS_UIWORLD_API Result<void> RegisterInputIconSettings(config::ConfigContext& context) noexcept;

// context의 InputIconSettings 값이다. context가 null이거나 InputIconSettings가 등록되지 않았으면
// (UiWorld RegisterSettings를 거치지 않은 문맥) null이다 — 부르는 쪽이 기본값을 쓰고 Warning을 한
// 번 남긴다(등록 안 된 struct의 ConfigContext::Get은 Fatal이다). 게임 스레드(문맥 소유 스레드).
// 포인터는 다음 Sync 전까지 유효하다.
ROCKS_UIWORLD_API const InputIconSettings*
FindInputIconSettings(const config::ConfigContext* context) noexcept;

} // namespace rocks
