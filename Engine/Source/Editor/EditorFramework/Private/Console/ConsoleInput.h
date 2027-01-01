#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

class Application;
class ComboButton;
class ConsoleSession;
struct KeyEvent;
class SuggestionTextBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 상태 표시줄 콘솔 입력이다(Docs/Design/RocksStrata 44.4.3 2 — UE SConsoleInputBox): 실행기 콤보
// ("Cmd" 하나)와 제안·이력이 있는 입력 상자다. 제안 목록은 위로 열린다. Enter는 줄을 실행하고
// 상자를 비운다. Esc는 목록을 닫고, 글자가 있으면 지우고, 비어 있으면 콘솔에 오기 전 초점으로
// 돌아간다. 콘솔 키(isConsoleKey)는 글자로 들어가지 않고 onConsoleKey를 부른다(초점 → 서랍 → 닫기
// 순환).
//
// 사용 예:
//   auto input = SharedPtr<ConsoleInput>::TryMake(allocator, allocator);
//   (void)input.Value()->Initialize({.console = &console, .shaper = shaper, .spacing = 4.0f});
//   (void)input.Value()->FocusInput(true);
//
// 수명: console과 두 함수가 캡처한 대상은 이 요소보다 오래 산다.
class ConsoleInput final : public ui::Frame {
    ROCKS_UI_ELEMENT(ConsoleInput, ui::Frame)

public:
    struct InitArgs {
        ui::ConsoleSession* console = nullptr;
        SharedPtr<ui::TextShaper> shaper;
        // 콤보 안 아이콘과 글자 사이, 콤보와 상자 사이 간격이다.
        float spacing = 0.0f;
        // chord가 지금 콘솔 명령 단축키인지다(비면 콘솔 키가 없다).
        Delegate<bool(const ui::KeyChord&)> isConsoleKey{};
        Delegate<void()> onConsoleKey{};
    };

    explicit ConsoleInput(Allocator& allocator) noexcept;

    // 한 번만 부른다(두 번째는 AlreadyExists). 오류: console·shaper가 없으면 InvalidArgument,
    // 할당·글자 셰이핑 오류.
    Result<void> Initialize(InitArgs&& args) noexcept;

    // 지금 초점을 기억하고 입력 상자로 옮긴다. fromKey가 참이면 명령을 부른 키를 뒤따르는 글자
    // 하나는 상자에 넣지 않는다.
    // 오류: 창에 붙기 전이면 NotReady, 초점 이동 오류.
    Result<void> FocusInput(bool fromKey) noexcept;
    // 초점을 콘솔에 오기 전 요소(FocusInput이나 마우스 누름 직전)로 돌린다. 그 요소가 없으면 초점을
    // 비운다(창 초점).
    void RestoreFocus() noexcept;
    bool HasInputFocus() const noexcept;

    // 상자를 누르기 직전의 초점을 기억한다(누름이 초점을 옮긴다).
    ui::PointerReply OnPreviewPointerDown(const ui::PointerEvent& event) noexcept override;

    ui::SuggestionTextBox* Input() const noexcept {
        return input_.Get();
    }

    ui::ComboButton* ExecutorCombo() const noexcept {
        return combo_.Get();
    }

private:
    Result<SharedPtr<ui::Element>> MakeExecutorMenu() noexcept;
    Result<void> BuildCombo(float spacing) noexcept;
    Result<void> BuildInput() noexcept;
    bool PreviewKey(const ui::KeyEvent& key) noexcept;
    void Submit(StringView text) noexcept;
    // 콘솔 밖에 있는 지금 초점을 돌아갈 자리로 기억한다(콘솔 안이면 그대로 둔다).
    void RememberFocus(const ui::Application& app) noexcept;
    void ClearInput() noexcept;

    Allocator& allocator_;
    ui::ConsoleSession* console_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    Delegate<bool(const ui::KeyChord&)> isConsoleKey_;
    Delegate<void()> onConsoleKey_;
    SharedPtr<ui::ComboButton> combo_;
    SharedPtr<ui::SuggestionTextBox> input_;
    WeakPtr<ui::Element> previousFocus_;
    // 콘솔 키 누름 바로 뒤에 오는 글자 사건을 버린다(다음 키 누름·뗌에 꺼진다).
    bool swallowText_ = false;
};

} // namespace rocks::editor
