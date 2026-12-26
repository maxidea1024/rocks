#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {

class CustomDialog;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class ShellExtensions;

// 저장 물음의 단추 번호다(CustomDialog 결과).
enum class UnsavedWorkButton : uint8 {
    Save,
    DontSave,
    Cancel
};

// 확장이 등록한 저장하지 않은 일(UnsavedWorkExtension)을 하나씩 묻는다(Docs/Design/Localization
// 7.10절 "LZ18b 구현 규칙"). ShellExitPrompts의 사슬이 부른다.
//
// 수명: extensions는 이 객체보다 오래 산다. 물을 창은 AttachWindow부터 DetachWindow까지다. UI
// 스레드 전용이다.
class ShellUnsavedWork final {
public:
    using Continuation = Delegate<void()>;

    ShellUnsavedWork(Allocator& allocator, ShellExtensions& extensions,
                     SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ShellUnsavedWork() noexcept;

    ShellUnsavedWork(const ShellUnsavedWork&) = delete;
    ShellUnsavedWork& operator=(const ShellUnsavedWork&) = delete;

    // 물음을 anchor가 붙은 창 위에 연다.
    void AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept;
    void DetachWindow() noexcept;

    // 물을 것이 있는지다.
    bool HasWork() const noexcept;
    bool IsPrompting() const noexcept;

    // 모두 저장하거나 저장하지 않기로 했으면 next를 부른다(물을 것이 없으면 바로). Cancel이거나
    // 저장에 실패하거나 물음을 열지 못하면 부르지 않는다.
    void Confirm(Continuation&& next) noexcept;

    // 열린 물음이다(시험 — 없으면 null).
    ui::CustomDialog* Dialog() const noexcept;

private:
    // after 번호 뒤의 첫 물을 일을 묻는다. 없으면 pending_을 부른다.
    void AskNext(uint64 after) noexcept;
    void HandleClosed(uint64 asked, int32 result) noexcept;

    Allocator& allocator_;
    ShellExtensions& extensions_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Element> anchor_;
    SharedPtr<ui::CustomDialog> dialog_;
    Continuation pending_;
};

} // namespace rocks::editor
