#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextCommitReason.h>

namespace rocks::ui {

class Application;
class Button;
class EditableTextBox;
class HorizontalStack;
class TextComboBox;
class TextShaper;

// 편집 콤보 값이다(UE SEditableComboBox.h 105–347행: 버튼은 NoBorder·안 여백 2·칸 여백 1(테마 키
// "EditableComboBox.ButtonPadding"·"EditableComboBox.SlotPadding" — Docs/Design/UiToolkit 42장),
// 아이콘 12(더하기 PlusSymbol·지우기 Cross·이름 바꾸기 ellipsis — StarshipCoreStyle.cpp
// 1650–1653행), 확인 16, 콤보 여백 (4, 2), 목록 최대 높이 450).

// 편집 콤보다(Docs/Design/UiToolkit 31.7절 — UE SEditableComboBox): 평소에는 문자열 콤보 + 이름
// 바꾸기 버튼, 이름 바꾸기 중에는 같은 자리에 편집 상자 + 확인 버튼을 보인다. 오른쪽 끝에 더하기·
// 지우기 버튼. 이름 바꾸기는 onGetEditableText가 있어야 시작하고(편집 시작 글자를 준다), 편집
// 중에는 더하기·지우기·이름 바꾸기가 꺼지며, 고른 항목이 없으면 지우기·이름 바꾸기가 꺼진다.
// 확정(Enter· 확인 버튼·초점 잃음)은 OnRenamed로 알리고 Escape(취소)는 알리지 않는다(UE 333행).
//
// 사용 예:
//   auto combo = SharedPtr<EditableComboBox>::TryMake(allocator, allocator, shaper);
//   (void)combo.Value()->Initialize({.options = names, .selected = 0, .onAdd = ..., ...});
class ROCKS_UIFRAMEWORK_API EditableComboBox final : public Element {
    ROCKS_UI_ELEMENT(EditableComboBox, Element)

public:
    using SelectionHandler = Delegate<void(int32, StringView, SelectionCause)>;
    // 편집을 시작할 글자를 out에 쓴다. 거짓이면 이름 바꾸기를 시작하지 않는다.
    using EditableTextFactory = Delegate<bool(String&)>;
    using RenameHandler = Delegate<void(StringView, TextCommitReason)>;
    struct Args {
        Span<const StringView> options{};
        int32 selected = -1;
        float fontSize = 0;
        SelectionHandler onSelectionChanged{};
        Delegate<void()> onAdd{};
        Delegate<void()> onRemove{};
        EditableTextFactory onGetEditableText{};
        RenameHandler onRenamed{};
        bool renameVisible = true;
        StringView addToolTip{};
        StringView removeToolTip{};
        StringView renameToolTip{};
    };

    // platform은 이름 바꾸기 상자의 클립보드다.
    EditableComboBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                     Platform platform) noexcept;
    ~EditableComboBox() noexcept override;

    // 한 번만 부른다(AlreadyExists). 실패는 TextComboBox·EditableTextBox 초기화와 같다.
    Result<void> Initialize(Args&& args) noexcept;
    // 이름 바꾸기를 시작한다(이름 바꾸기 버튼과 같다). 고른 항목이 없거나 onGetEditableText가
    // 없거나 거짓이면 NotReady다.
    Result<void> BeginRename() noexcept;
    bool IsRenaming() const noexcept;
    TextComboBox* Combo() const noexcept;
    EditableTextBox* RenameBox() const noexcept;
    Button* AddButton() const noexcept;
    Button* RemoveButton() const noexcept;
    Button* RenameButton() const noexcept;
    Button* ConfirmButton() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Result<SharedPtr<Button>> MakeIconButton(VectorImageKey icon, Vec2 size,
                                             const String& toolTip) noexcept;
    void FinishRename(StringView text, TextCommitReason reason) noexcept;
    // 접힌 편집 상자·확인 버튼에 있던 초점을 콤보로 옮긴다.
    void MoveFocusToCombo(Application& app) noexcept;
    // 초점이 옮겨 가는 중에 끝난 이름 바꾸기다: 다음 프레임 시작에 초점이 비었거나 접힌 부품에
    // 있을 때만 콤보로 옮긴다(그 사이 다른 요소가 받은 초점은 두고, 다시 편집 중이면 그만둔다).
    void QueueFocusToCombo() noexcept;
    void UpdateButtons() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    SharedPtr<HorizontalStack> row_;
    SharedPtr<TextComboBox> combo_;
    SharedPtr<EditableTextBox> box_;
    SharedPtr<Button> confirm_;
    SharedPtr<Button> rename_;
    SharedPtr<Button> add_;
    SharedPtr<Button> remove_;
    String addTip_;
    String removeTip_;
    String renameTip_;
    bool renaming_ = false;
    bool renameVisible_ = true;
    SelectionHandler onSelection_;
    Delegate<void()> onAdd_;
    Delegate<void()> onRemove_;
    EditableTextFactory onGetEditableText_;
    RenameHandler onRenamed_;
};

} // namespace rocks::ui
