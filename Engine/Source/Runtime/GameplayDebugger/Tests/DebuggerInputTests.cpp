#include "../Private/DebuggerInput.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <GameplayDebugger/GameplayDebuggerSettings.h>
#include <Input/InputEvent.h>
#include <Input/InputState.h>
#include <TestSupport/Test.h>

// 디버거의 키 시험이다(Docs/Design/GameplayDebugger 3.4절). 게임 없이 입력 상태만 돌린다.
namespace rocks::test::debugger_input_tests_file {

namespace {

using detail::DebuggerInput;
using detail::DebuggerKeyBinding;
using detail::DebuggerKeys;
using detail::DebuggerRequest;
using detail::DebuggerRequestKind;
using input::InputEvent;
using input::Key;

constexpr double HoldSeconds = 0.2;

// 프레임마다 이벤트를 넣고 디버거가 읽게 한다.
struct InputScene {
    InputScene() noexcept : debugger(system) {
        debugger.SetKeys(DebuggerKeys::From(nullptr));
    }

    // 프레임 하나다. 받은 요청은 다음 Frame까지 남는다.
    void Frame(std::initializer_list<InputEvent> events, double seconds) noexcept {
        now += seconds;
        debugger.ClearRequests();
        source.BeginFrame(Span<const InputEvent>(events.begin(), events.size()));
        // PlayerController처럼 사본에서 숨긴다. 원본은 다음 프레임에 이어 쓴다.
        input = source;
        debugger.Read(input, now, HoldSeconds, isActive, bindings);
    }

    // 요청이 kinds와 같은 차례인지다.
    bool Asked(std::initializer_list<DebuggerRequestKind> kinds) const noexcept {
        const Span<const DebuggerRequest> requests = debugger.Requests();
        bool same = requests.Size() == kinds.size();
        for (usize index = 0; same && index < requests.Size(); ++index) {
            same = requests[index].kind == kinds.begin()[index];
        }

        return same;
    }

    SystemAllocator system;
    input::InputState source;
    // 디버거가 읽고 숨긴 사본이다. 게임이 보는 입력이다.
    input::InputState input;
    DebuggerInput debugger;
    Span<const DebuggerKeyBinding> bindings;
    double now = 100.0;
    bool isActive = false;
};

} // namespace

// 짧게 누르면 뗄 때 켜고 끈다. 게임은 누름도 뗌도 보지 못한다.
TEST(DebuggerInput_TapToggles) {
    InputScene scene;
    scene.Frame({InputEvent::KeyDown(Key::Apostrophe)}, 0.0);
    CHECK(scene.Asked({}));
    CHECK(!scene.input.IsDown(Key::Apostrophe) && !scene.input.WasPressed(Key::Apostrophe));
    scene.Frame({}, HoldSeconds * 0.9);
    CHECK(scene.Asked({}));
    CHECK(!scene.input.IsDown(Key::Apostrophe));
    scene.Frame({InputEvent::KeyUp(Key::Apostrophe)}, 0.0);
    CHECK(scene.Asked({DebuggerRequestKind::Toggle}));
    CHECK(!scene.input.WasReleased(Key::Apostrophe));
    scene.Frame({}, 0.1);
    CHECK(scene.Asked({}));
}

// 정한 시간부터 고르기이고, 떼어도 끄지 않는다. Shift를 누르면 자기 Pawn이다.
TEST(DebuggerInput_HoldSelects) {
    InputScene scene;
    scene.Frame({InputEvent::KeyDown(Key::Apostrophe)}, 0.0);
    scene.Frame({}, HoldSeconds);
    CHECK(scene.Asked({DebuggerRequestKind::SelectViewed}));
    scene.Frame({InputEvent::KeyDown(Key::LeftShift)}, 0.01);
    CHECK(scene.Asked({DebuggerRequestKind::SelectOwn}));
    // Shift는 디버거의 키가 아니다. 게임도 본다.
    CHECK(scene.input.IsDown(Key::LeftShift));
    scene.Frame({InputEvent::KeyUp(Key::LeftShift)}, 0.01);
    CHECK(scene.Asked({DebuggerRequestKind::SelectViewed}));
    scene.Frame({InputEvent::KeyUp(Key::Apostrophe)}, 0.01);
    CHECK(scene.Asked({}));
}

// Shift를 누른 채 짧게 누르면 자기 Pawn으로 켠다. Shift는 떼는 순간의 것이다.
TEST(DebuggerInput_ShiftTapTogglesOnOwnPawn) {
    InputScene scene;
    scene.Frame({InputEvent::KeyDown(Key::RightShift)}, 0.0);
    scene.Frame({InputEvent::KeyDown(Key::Apostrophe)}, 0.0);
    scene.Frame({InputEvent::KeyUp(Key::Apostrophe)}, 0.01);
    CHECK(scene.Asked({DebuggerRequestKind::ToggleOwn}));
    scene.Frame({InputEvent::KeyDown(Key::Apostrophe)}, 0.0);
    scene.Frame({InputEvent::KeyUp(Key::RightShift)}, 0.01);
    scene.Frame({InputEvent::KeyUp(Key::Apostrophe)}, 0.01);
    CHECK(scene.Asked({DebuggerRequestKind::Toggle}));
}

// 한 프레임 안에 누르고 떼어도 놓치지 않는다.
TEST(DebuggerInput_TapWithinOneFrame) {
    InputScene scene;
    scene.Frame({InputEvent::KeyDown(Key::Apostrophe), InputEvent::KeyUp(Key::Apostrophe)}, 0.0);
    CHECK(scene.Asked({DebuggerRequestKind::Toggle}));
    CHECK(!scene.input.WasPressed(Key::Apostrophe) && !scene.input.WasReleased(Key::Apostrophe));
}

// UI가 입력을 가져가 키가 뗌 없이 사라지면 켜고 끄지 않는다.
TEST(DebuggerInput_LostKeyDoesNothing) {
    InputScene scene;
    scene.Frame({InputEvent::KeyDown(Key::Apostrophe)}, 0.0);
    scene.source = input::InputState();
    scene.Frame({}, 0.01);
    CHECK(scene.Asked({}));
    // 다시 누르면 처음부터다.
    scene.Frame({InputEvent::KeyDown(Key::Apostrophe)}, 1.0);
    scene.Frame({InputEvent::KeyUp(Key::Apostrophe)}, 0.01);
    CHECK(scene.Asked({DebuggerRequestKind::Toggle}));
}

// 꺼져 있으면 숫자 키는 게임 것이다. 켜기 전에 누르던 키도 뗄 때까지 게임 것이다.
TEST(DebuggerInput_LeavesTheKeysOfTheGame) {
    InputScene scene;
    scene.Frame({InputEvent::KeyDown(Key::Numpad1)}, 0.0);
    CHECK(scene.Asked({}));
    CHECK(scene.input.WasPressed(Key::Numpad1));

    scene.isActive = true;
    scene.Frame({}, 0.01);
    CHECK(scene.Asked({}));
    CHECK(scene.input.IsDown(Key::Numpad1));
    scene.Frame({InputEvent::KeyUp(Key::Numpad1)}, 0.01);
    CHECK(scene.input.WasReleased(Key::Numpad1));

    scene.Frame({InputEvent::KeyDown(Key::Numpad1)}, 0.01);
    REQUIRE(scene.Asked({DebuggerRequestKind::Slot}));
    CHECK(scene.debugger.Requests()[0].index == 1);
    CHECK(!scene.input.IsDown(Key::Numpad1));
    // 누른 채로 꺼져도 뗄 때까지 숨긴다.
    scene.isActive = false;
    scene.Frame({}, 0.01);
    CHECK(!scene.input.IsDown(Key::Numpad1));
    scene.Frame({InputEvent::KeyUp(Key::Numpad1)}, 0.01);
    CHECK(!scene.input.WasReleased(Key::Numpad1));
    scene.Frame({InputEvent::KeyDown(Key::Numpad1)}, 0.01);
    CHECK(scene.input.WasPressed(Key::Numpad1));
}

TEST(DebuggerInput_ChangesTheRow) {
    InputScene scene;
    scene.isActive = true;
    scene.Frame({InputEvent::KeyDown(Key::NumpadAdd)}, 0.0);
    CHECK(scene.Asked({DebuggerRequestKind::NextRow}));
    scene.Frame({InputEvent::KeyDown(Key::NumpadSubtract)}, 0.0);
    CHECK(scene.Asked({DebuggerRequestKind::PreviousRow}));
}

// 카메라는 Shift, Ctrl, Alt 없이, 게임 UI는 Ctrl만 누르고 받는다. 나머지는 게임의 것이다.
TEST(DebuggerInput_ScreenToolsNeedTheirModifiers) {
    InputScene scene;
    scene.Frame({InputEvent::KeyDown(Key::Tab)}, 0.0);
    CHECK(scene.Asked({}) && scene.input.WasPressed(Key::Tab));
    scene.Frame({InputEvent::KeyUp(Key::Tab)}, 0.0);
    scene.isActive = true;
    scene.Frame({InputEvent::KeyDown(Key::Tab), InputEvent::KeyDown(Key::Grave)}, 0.0);
    CHECK(scene.Asked({DebuggerRequestKind::ToggleCamera}));
    CHECK(!scene.input.IsDown(Key::Tab) && scene.input.WasPressed(Key::Grave));
    scene.Frame({InputEvent::KeyUp(Key::Tab), InputEvent::KeyUp(Key::Grave),
                 InputEvent::KeyDown(Key::LeftControl)},
                0.0);
    scene.Frame({InputEvent::KeyDown(Key::Tab), InputEvent::KeyDown(Key::Grave)}, 0.0);
    CHECK(scene.Asked({DebuggerRequestKind::ToggleGameUi}));
    CHECK(scene.input.WasPressed(Key::Tab) && !scene.input.IsDown(Key::Grave));
}

// 항목의 키는 켠 항목만, Shift와 Ctrl과 Alt가 같을 때만 받는다.
TEST(DebuggerInput_CategoryKeysNeedTheirModifiers) {
    DebuggerKeyBinding bindings[2];
    bindings[0].key.key = Key::R;
    bindings[0].isEnabled = true;
    bindings[1].key.key = Key::R;
    bindings[1].key.shift = true;
    bindings[1].isEnabled = true;
    InputScene scene;
    scene.isActive = true;
    scene.bindings = bindings;
    scene.Frame({InputEvent::KeyDown(Key::R)}, 0.0);
    REQUIRE(scene.Asked({DebuggerRequestKind::CategoryKey}));
    CHECK(scene.debugger.Requests()[0].index == 0);
    scene.Frame({InputEvent::KeyUp(Key::R), InputEvent::KeyDown(Key::RightShift)}, 0.0);
    scene.Frame({InputEvent::KeyDown(Key::R)}, 0.0);
    REQUIRE(scene.Asked({DebuggerRequestKind::CategoryKey}));
    CHECK(scene.debugger.Requests()[0].index == 1);

    scene.Frame({InputEvent::KeyUp(Key::R), InputEvent::KeyDown(Key::LeftControl)}, 0.0);
    scene.Frame({InputEvent::KeyDown(Key::R)}, 0.0);
    CHECK(scene.Asked({}));
    CHECK(scene.input.WasPressed(Key::R));

    scene.Frame({InputEvent::KeyUp(Key::R), InputEvent::KeyUp(Key::LeftControl)}, 0.0);
    bindings[1].isEnabled = false;
    scene.Frame({InputEvent::KeyDown(Key::R)}, 0.0);
    CHECK(scene.Asked({}));
    CHECK(scene.input.WasPressed(Key::R));
}

// 설정의 키 이름이다. 비운 칸은 기본 키다.
TEST(DebuggerInput_ReadsTheKeysOfTheSettings) {
    SystemAllocator system;
    GameplayDebuggerSettings settings(system);
    REQUIRE(settings.activationKey.TryAssign("F9"));
    REQUIRE(settings.categoryKeys.TryEmplaceBack(system));
    REQUIRE(settings.categoryKeys.TryEmplaceBack(system));
    REQUIRE(settings.categoryKeys[1].TryAssign("one"));
    REQUIRE(settings.cameraKey.TryAssign("F8"));
    REQUIRE(GameplayDebuggerSettings::Validate(settings));
    const DebuggerKeys keys = DebuggerKeys::From(&settings);
    CHECK(keys.activation == Key::F9 && keys.nextRow == Key::NumpadAdd);
    CHECK(keys.slots[0] == Key::Numpad0 && keys.slots[1] == Key::Digit1);
    CHECK(keys.slots[2] == Key::Numpad2);
    CHECK(keys.camera == Key::F8 && keys.gameUi == Key::Grave);
    CHECK(keys.Contains(Key::F8) && keys.Contains(Key::Grave) && !keys.Contains(Key::Tab));
    CHECK(keys.Contains(Key::Digit1) && !keys.Contains(Key::Numpad1));
}

// 쓸 수 없는 값이면 그 설정을 받지 않는다.
TEST(DebuggerInput_RejectsBadSettings) {
    SystemAllocator system;
    GameplayDebuggerSettings settings(system);
    REQUIRE(GameplayDebuggerSettings::Validate(settings));
    REQUIRE(settings.nextRowKey.TryAssign("NoSuchKey"));
    CHECK(GameplayDebuggerSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    // 마우스와 패드의 키는 받지 않는다.
    REQUIRE(settings.nextRowKey.TryAssign("LeftMouseButton"));
    CHECK(!GameplayDebuggerSettings::Validate(settings));
    settings.nextRowKey.Clear();
    settings.maxSelectDistance = 0.0;
    CHECK(!GameplayDebuggerSettings::Validate(settings));
    settings.maxSelectDistance = 10.0;
    settings.maxSelectAngle = 181.0f;
    CHECK(!GameplayDebuggerSettings::Validate(settings));
    settings.maxSelectAngle = 180.0f;
    CHECK(GameplayDebuggerSettings::Validate(settings));
    // 0이면 짧게 누를 수 없어 끌 수 없다.
    settings.holdMilliseconds = 0;
    CHECK(!GameplayDebuggerSettings::Validate(settings));
    settings.holdMilliseconds = 1;
    CHECK(GameplayDebuggerSettings::Validate(settings));
    for (usize index = 0; index <= detail::DebuggerSlotsPerRow; ++index) {
        REQUIRE(settings.categoryKeys.TryEmplaceBack(system));
    }

    CHECK(!GameplayDebuggerSettings::Validate(settings));
}

// 같은 키를 두 곳에 쓸 수 없다. 비운 칸의 기본 키와도 겹치지 않아야 한다.
TEST(DebuggerInput_RejectsRepeatedKeys) {
    SystemAllocator system;
    GameplayDebuggerSettings settings(system);
    REQUIRE(settings.activationKey.TryAssign("NumPadNine"));
    CHECK(!GameplayDebuggerSettings::Validate(settings));
    CHECK(DebuggerKeys::From(&settings).FindRepeated() == Key::Numpad9);
    REQUIRE(settings.activationKey.TryAssign("F9"));
    CHECK(GameplayDebuggerSettings::Validate(settings));
    CHECK(DebuggerKeys::From(&settings).FindRepeated() == Key::None);
    REQUIRE(settings.nextRowKey.TryAssign("F9"));
    CHECK(!GameplayDebuggerSettings::Validate(settings));
    settings.nextRowKey.Clear();
    REQUIRE(settings.gameUiKey.TryAssign("Tab"));
    CHECK(DebuggerKeys::From(&settings).FindRepeated() == Key::Tab);
    REQUIRE(settings.gameUiKey.TryAssign("Tilde"));
    CHECK(GameplayDebuggerSettings::Validate(settings));
}

} // namespace rocks::test::debugger_input_tests_file
