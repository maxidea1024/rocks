#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/TextCommitReason.h>

namespace rocks::ui {

class CustomDialog;
class EditableTextBox;
class Element;
class Grid;
class TextComboBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// LevelScriptNameDialog가 묻는 이름의 종류다.
enum class LevelScriptNameKind : uint8 {
    // 새 레벨 스크립트의 파일이다. 패키지의 Levels 폴더 아래 경로이고 폴더를 '/'로 나눈다
    // (`Maps/Stage01`).
    File,
    // Actor를 가리킬 새 필드다. 이름 하나이고 패키지를 묻지 않는다.
    Field
};

// 레벨 스크립트에 새로 만드는 것의 이름을 묻는 대화상자다(Docs/Design/LevelScript 4.8절 "생성
// 경로"): 묻는 까닭, 이름 칸, 패키지 칸(File만), 확인(Create나 Add)과 Cancel 단추. 쓸 수 없는
// 이름이면 까닭을 칸에 보이고 확인 단추를 끈다. 한 번만 연다. 놓으면 답 없이 닫는다. UI 스레드
// 전용이다.
//
// 사용 예:
//   auto dialog = UniquePtr<LevelScriptNameDialog>::TryMake(allocator, allocator);
//   auto shown = dialog.Value()->Show({.from = anchor, .shaper = shaper, .platform = platform,
//                                      .note = note, .name = "Maps/Stage01",
//                                      .packages = names, .reply = reply});
class LevelScriptNameDialog final {
public:
    // 닫힐 때 한 번 부른다. created가 거짓이면 취소이고 name은 비어 있다. package는 고른 패키지의
    // 번호다(Field면 0). 이 안에서 대화상자를 놓아도 된다.
    using Reply = Delegate<void(bool created, StringView name, usize package)>;

    struct Args {
        // 이것이 붙은 창 위에 모달로 뜬다.
        const ui::Element& from;
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        LevelScriptNameKind kind = LevelScriptNameKind::File;
        // 묻는 까닭이다. 비면 줄이 없다.
        Text note{};
        // 이름의 초안이다.
        StringView name{};
        // 고를 패키지의 이름이다. 하나면 고르는 칸 대신 그 이름을 보인다. 첫째가 처음 값이다.
        // Field면 비운다.
        Span<const StringView> packages{};
        Reply reply{};
    };

    explicit LevelScriptNameDialog(Allocator& allocator) noexcept;
    ~LevelScriptNameDialog() noexcept;

    LevelScriptNameDialog(const LevelScriptNameDialog&) = delete;
    LevelScriptNameDialog& operator=(const LevelScriptNameDialog&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 대화상자 만들기·열기의 오류(reply는
    // 불리지 않는다).
    Result<void> Show(Args&& args) noexcept;

    // 시험이 보는 부품이다(열기 전 null). 고를 패키지가 없으면 PackageBox도 null이다.
    ui::CustomDialog* Dialog() const noexcept;
    ui::EditableTextBox* NameBox() const noexcept;
    ui::TextComboBox* PackageBox() const noexcept;

private:
    Result<SharedPtr<ui::Element>> MakeContent(const Args& args) noexcept;
    Result<SharedPtr<ui::Element>> MakePackageCell(const Args& args) noexcept;
    Result<void> AddRow(ui::Grid& grid, const Args& args, const Text& label,
                        const SharedPtr<ui::Element>& field, uint32 row) const noexcept;
    void HandleNameChanged(StringView name) noexcept;
    void HandleCommitted(StringView name, ui::TextCommitReason reason) noexcept;
    void HandleClosed(int32 button) noexcept;
    // 칸의 글을 쓸 수 있는지 보고 오류와 단추를 맞춘다. 쓸 수 있으면 참이다.
    bool Verify(StringView name) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::CustomDialog> dialog_;
    SharedPtr<ui::EditableTextBox> name_;
    SharedPtr<ui::TextComboBox> package_;
    Reply reply_;
    LevelScriptNameKind kind_ = LevelScriptNameKind::File;
};

} // namespace rocks::editor
