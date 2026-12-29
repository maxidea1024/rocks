#pragma once

#include "InputGamepadLink.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <InputActions/InputKey.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ComboButton;
class StackPanel;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class InputKeyListenButton;
class InputKeyPicker;

// 매핑의 키를 보이고 고치는 칸이다(Docs/Design/InputActions 9.5절 — UE SKeySelector): 앞에 듣기
// 단추, 뒤에 키 이름이 든 콤보. 값을 쥐지 않는다. 고르면 onChosen을 부르고, 쓴 값은 부르는 쪽이
// ShowKey로 다시 넣는다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto box = SharedPtr<InputKeyBox>::TryMake(allocator, allocator);
//   auto ready = box.Value()->Initialize({.shaper = shaper, .platform = platform,
//                                         .fontSize = fontSize, .gamepads = link,
//                                         .onChosen = ...});
//   (void)box.Value()->ShowKey(binding.key.View());
class InputKeyBox final : public ui::Element {
    ROCKS_UI_ELEMENT(InputKeyBox, ui::Element)

public:
    struct Args {
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        float fontSize = 0;
        // 듣는 동안 읽는 패드다. 비우면 패드 없이 듣는다.
        SharedPtr<InputGamepadLink> gamepads{};
        // 새로 고른 키다. 비우는 항목이면 잘못된 키다(IsValid가 거짓). 보이던 키와 같으면 부르지
        // 않는다. 부르는 동안 이 칸을 트리에서 떼도 된다.
        Delegate<void(input::InputKey)> onChosen{};
    };

    explicit InputKeyBox(Allocator& allocator) noexcept;
    ~InputKeyBox() noexcept override;

    // 처음에는 빈 키를 보인다. 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument,
    // 할당·셰이핑의 오류.
    Result<void> Initialize(Args&& args) noexcept;

    // 매핑에 적힌 이름을 보인다. 빈 이름은 "None"이고, 모르는 이름은 글자 그대로와 경고 아이콘이다.
    // 오류: Initialize 전 NotReady, 할당·셰이핑의 오류.
    Result<void> ShowKey(StringView storedName) noexcept;
    // 고른 대상들의 값이 다름을 보인다. 오류는 ShowKey와 같다.
    Result<void> ShowMultipleValues() noexcept;

    // 시험이 보는 부품이다.
    InputKeyListenButton* ListenButton() const noexcept;
    ui::ComboButton* Combo() const noexcept;
    ui::TextLabel* Label() const noexcept;
    // 열린 메뉴의 내용이다. 닫혀 있으면 null이다.
    InputKeyPicker* Picker() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    enum class Shown : uint8 {
        Nothing,
        Key,
        MultipleValues
    };

    Result<void> BuildParts(ui::StackPanel& row) noexcept;
    Result<void> ShowText(const Text& text) noexcept;
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;
    // 보이는 키다. 값이 여럿이거나 모르는 이름이면 빈 값이다.
    Optional<input::InputKey> ShownKey() const noexcept;
    void Choose(input::InputKey key) noexcept;

    Allocator& allocator_;
    Args args_{};
    SharedPtr<ui::StackPanel> row_;
    SharedPtr<InputKeyListenButton> listen_;
    SharedPtr<ui::ComboButton> combo_;
    SharedPtr<ui::TextLabel> label_;
    String storedName_;
    Shown shown_ = Shown::Nothing;
};

} // namespace rocks::editor
