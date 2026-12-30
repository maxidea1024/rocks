#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class EditableTextBox;
class TextShaper;
class UiTimer;
enum class TextCommitReason : uint8;

} // namespace rocks::ui

namespace rocks::editor {

// 메뉴 안에서 새 커브의 이름을 받는 칸이다(Docs/Design/MeshEditor 17.11절 MX9g2 4 — UE
// STextEntryPopup). 치는 동안 쓸 수 없는 이름이면 칸에 까닭을 보인다. 열리면 바로 칠 수 있게
// 칸이 초점을 받는다(UE와 같이 다음 프레임). 소유 스레드 전용이다.
//
// 사용 예:
//   auto entry = SharedPtr<CurveNameEntry>::TryMake(allocator, allocator);
//   auto ready = entry.Value()->Initialize({.shaper = shaper, .platform = platform,
//                                           .check = ..., .entered = ...});
//   menu.AddWidget(Text(NewNameText), entry.Value());
class CurveNameEntry final : public ui::Element {
    ROCKS_UI_ELEMENT(CurveNameEntry, ui::Element)

public:
    struct Args {
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 쓸 수 없는 까닭이다. 쓸 수 있으면 빈 글이다. 빈 글자로는 부르지 않는다.
        Delegate<Text(StringView)> check{};
        // Enter를 누르면 한 번만 부른다. 앞뒤 빈칸을 뗀 글이고, 비었거나 쓸 수 있는 이름이다.
        // 부르는 동안 이 칸이 없어져도 된다.
        Delegate<void(StringView)> entered{};
    };

    explicit CurveNameEntry(Allocator& allocator) noexcept;
    ~CurveNameEntry() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑의 오류.
    Result<void> Initialize(Args&& args) noexcept;

    ui::EditableTextBox* Box() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 까닭을 칸에 보이고, 쓸 수 있으면 참이다.
    bool Check(StringView text) noexcept;
    void RequestFocus() noexcept;
    void FocusBox() noexcept;
    void HandleCommitted(StringView text, ui::TextCommitReason reason) noexcept;

    Allocator& allocator_;
    Args args_{};
    SharedPtr<ui::EditableTextBox> box_;
    SharedPtr<ui::UiTimer> focusTimer_;
    bool focusRequested_ = false;
};

} // namespace rocks::editor
