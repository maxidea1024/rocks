#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/TextCommitReason.h>

namespace rocks::ui {

class CustomDialog;
class EditableTextBox;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// morph target 하나의 새 이름을 묻는 대화상자다(Docs/Design/MeshEditor 17.10절 MX9f2 1): 지금
// 이름과 새 이름 칸, Rename·Cancel 단추. 쓸 수 없는 이름이면 까닭을 칸에 보이고 Rename을 끈다.
// 한 번만 연다. 놓으면 답 없이 닫는다. UI 스레드 전용이다.
//
// 사용 예:
//   auto dialog = UniquePtr<MorphTargetRenameDialog>::TryMake(allocator, allocator);
//   auto shown = dialog.Value()->Show({.from = *list, .shaper = shaper, .platform = platform,
//                                      .name = "Smile", .check = check, .reply = reply});
class MorphTargetRenameDialog final {
public:
    // name을 쓸 수 없는 까닭이다. 쓸 수 있으면 빈 글이다.
    using Check = Delegate<Text(StringView name)>;
    // 닫힐 때 한 번 부른다. renamed가 참이면 name이 새 이름이고, 취소했으면 빈 글이다. 이 안에서
    // 대화상자를 놓아도 된다.
    using Reply = Delegate<void(bool renamed, StringView name)>;

    struct Args {
        // 이것이 붙은 창 위에 모달로 뜬다.
        const ui::Element& from;
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 지금 이름이다.
        StringView name{};
        Check check{};
        Reply reply{};
    };

    explicit MorphTargetRenameDialog(Allocator& allocator) noexcept;
    ~MorphTargetRenameDialog() noexcept;

    MorphTargetRenameDialog(const MorphTargetRenameDialog&) = delete;
    MorphTargetRenameDialog& operator=(const MorphTargetRenameDialog&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 대화상자 만들기·열기의 오류(reply는
    // 불리지 않는다).
    Result<void> Show(Args&& args) noexcept;

    // 시험이 보는 부품이다(열기 전 null).
    ui::CustomDialog* Dialog() const noexcept;
    ui::EditableTextBox* NameBox() const noexcept;

private:
    Result<SharedPtr<ui::Element>> MakeContent(const Args& args) noexcept;
    void HandleNameChanged(StringView name) noexcept;
    void HandleCommitted(StringView name, ui::TextCommitReason reason) noexcept;
    void HandleClosed(int32 button) noexcept;
    // 칸의 글을 쓸 수 있는지 보고 오류와 단추를 맞춘다. 쓸 수 있으면 참이다.
    bool Verify(StringView name) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::CustomDialog> dialog_;
    SharedPtr<ui::EditableTextBox> box_;
    Check check_;
    Reply reply_;
};

} // namespace rocks::editor
