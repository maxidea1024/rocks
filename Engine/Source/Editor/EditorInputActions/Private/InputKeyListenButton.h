#pragma once

#include "InputGamepadLink.h"
#include "InputKeyListener.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Input/InputTypes.h>
#include <InputActions/InputKey.h>
#include <Localization/Text.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/InputPreview.h>
#include <UiFramework/Controls/Button.h>

namespace rocks::ui {

class Application;
class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

// 누르면 다음 입력을 키로 받는 단추다(Docs/Design/InputActions 9.5절 "듣기" — UE SKeySelector의 앞
// 단추). 키보드 키, 마우스 버튼, 휠, 패드 버튼과 축을 받고 그 입력은 다른 요소로 가지 않는다. 듣는
// 동안 아이콘이 주황이다. 키를 받거나, 단추를 다시 누르거나, 초점을 잃거나, 터치하면 그만둔다.
// 단추를 누른 사용자의 입력만 받고, 이 단추나 조상이 비활성이 되면 그만둔다. 소유 스레드
// 전용이다.
//
// 사용 예:
//   auto button = SharedPtr<InputKeyListenButton>::TryMake(allocator, allocator);
//   auto ready = button.Value()->Initialize({.shaper = shaper, .gamepads = link, .onHeard = ...});
class InputKeyListenButton final : public ui::Button {
    ROCKS_UI_ELEMENT(InputKeyListenButton, ui::Button)

public:
    struct Args {
        SharedPtr<ui::TextShaper> shaper{};
        // 듣는 동안만 연다. 비우면 패드 없이 듣는다.
        SharedPtr<InputGamepadLink> gamepads{};
        // 받은 키다. 부르는 동안 이 단추를 트리에서 떼도 된다. 떼면 그 키의 되풀이와 뗌은 더
        // 삼키지 않는다.
        Delegate<void(input::InputKey)> onHeard{};
    };

    explicit InputKeyListenButton(Allocator& allocator) noexcept;
    ~InputKeyListenButton() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당의 오류.
    Result<void> Initialize(Args&& args) noexcept;

    // 듣지 않을 때의 아이콘과 색, 툴팁을 정한다. 오류: Initialize 전 NotReady, 할당의 오류.
    Result<void> ShowIcon(ui::VectorImageKey icon, ui::ThemeSlot tint,
                          const Text& toolTip) noexcept;

    bool IsListening() const noexcept {
        return state_ == State::Listening;
    }

    // 키를 받지 않고 그만둔다. 듣고 있지 않으면 아무 일도 없다.
    void StopListening() noexcept;

    void OnFocusLost(uint32 user) noexcept override;
    void OnFocusHolderEnabledChanged(uint32 user, bool enabled) noexcept override;

protected:
    void OnActivated() noexcept override;

private:
    enum class State : uint8 {
        Idle,
        Listening,
        // 키로 받은 마우스 버튼의 뗌을 기다린다. 그 뗌이 아래 요소로 가지 않게 삼킨다.
        AwaitingButtonRelease,
        // 받은 키보드 키의 뗌을 기다린다. 그 키의 되풀이와 뗌을 삼킨다.
        AwaitingKeyRelease
    };

    // 듣기 시작한다. 실패하면 Warning을 남기고 듣지 않는다.
    void Listen(uint32 user, ui::FocusCause cause) noexcept;
    Result<void> Hook(ui::Application& app) noexcept;
    void Unhook() noexcept;
    void OpenGamepads(ui::Application& app) noexcept;
    void EndListening(State next) noexcept;
    // 이 단추까지 입력을 받는 길이 살아 있는지다(칸 전체가 읽기 전용이 되면 조상만 꺼진다).
    bool CanHear() const noexcept;
    // 듣기를 끝내고 알린다. 부른 뒤에는 이 단추가 없어졌을 수 있다.
    void Finish(input::InputKey key, State next) noexcept;

    bool Preview(const ui::InputPreview& input) noexcept;
    bool PreviewKey(const input::InputEvent& event) noexcept;
    bool PreviewPointer(const ui::PointerEvent& event) noexcept;
    bool PreviewButtonRelease(const ui::PointerEvent& event) noexcept;
    bool PreviewKeyRelease(const input::InputEvent& event) noexcept;
    void PollGamepads() noexcept;
    void RefreshIcon() noexcept;

    Allocator& allocator_;
    Args args_{};
    SharedPtr<ui::Frame> image_;
    ui::VectorImageKey icon_{};
    ui::ThemeSlot tint_ = ui::ThemeSlot::Foreground;
    InputKeyListener listener_;
    State state_ = State::Idle;
    uint32 user_ = 0;
    input::MouseButton awaitedButton_ = input::MouseButton::Left;
    input::Key awaitedKey_{};
    WeakPtr<ui::Application*> hookApp_;
    uint64 hook_ = 0;
    SharedPtr<ui::UiTimer> gamepadTimer_;
    bool gamepadsOpen_ = false;
};

} // namespace rocks::editor
