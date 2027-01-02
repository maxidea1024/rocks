#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <EditorFramework/Style/ClassIconCache.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/TextCommitReason.h>

namespace rocks::ui {

class Button;
class Frame;
class HorizontalStack;
class InlineEditableText;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 이름 줄 잠금 단추 여백이다(UE SDetailNameArea — 칸 여백 4·0·4·0, 내용 여백 4·2).
inline constexpr float InspectorLockSlotPadding = 4.0f;
inline constexpr float InspectorLockContentPaddingX = 4.0f;
inline constexpr float InspectorLockContentPaddingY = 2.0f;
// 이름 칸의 왼쪽과 오른쪽 여백이다(UE SDetailNameArea — 8·0·3·0).
inline constexpr float InspectorNameBefore = 8.0f;
inline constexpr float InspectorNameAfter = 3.0f;
// 이름의 글꼴 크기다(UE "DetailsView.NameTextBlockStyle").
inline constexpr float InspectorNameFontSize = 11.0f;

// 이름 줄이 보일 내용이다. 하나를 골랐으면 name이 그 이름이고 count는 비었다. 여럿이면 count가
// "3 objects"이고 name은 모두 같은 이름일 때만 있다(UE SObjectNameEditableTextBox).
struct InspectorNameShown {
    Text name;
    Text count;
    // 이름 칸의 툴팁이다(비면 없음).
    Text toolTip;
    // 눌러서 이름을 고칠 수 있는지다.
    bool editable = false;
};

// 이름을 고치는 쪽의 처리기다(InspectorPanel이 준다). 없으면 이름은 읽기 전용이다.
struct InspectorNameEditing {
    // 지금 고칠 수 있는지다(Tryout 중에는 아니다).
    Delegate<bool()> canEdit;
    // 거짓을 돌려주면 error에 문구를 둔다.
    Delegate<bool(StringView, Text&)> verify;
    // 사용자가 확정한 새 이름이다(바꾸지 않은 글은 오지 않는다).
    Delegate<void(StringView)> commit;
};

// Inspector 보기의 이름 줄이다(Docs/Design/RocksStrata 29장 ST6d3a — UE SDetailNameArea): 왼쪽에
// 클래스 아이콘과 선택 이름(초점을 둔 채
// 누르거나 F2로 고친다), 그다음 쓰는 쪽이 준 내용(컴포넌트 더하기 단추 — UE CustomContentSlot),
// 오른쪽 끝에 잠금 단추(아이콘 Lock·Unlock, 툴팁). 단추 누름은
// SetOnLockClicked로 알리고 상태는 보기가 SetLocked로 준다(이 요소는 상태를 바꾸지 않는다). 소유
// 스레드 전용이다.
class InspectorNameArea final : public ui::Element {
    ROCKS_UI_ELEMENT(InspectorNameArea, ui::Element)

public:
    InspectorNameArea(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~InspectorNameArea() noexcept override;

    // 이름 글·단추를 만든다. 한 번만 부른다(AlreadyExists). 셰이퍼가 없으면 InvalidArgument,
    // 만들기 오류.
    Result<void> Initialize() noexcept;

    // 선택 이름을 보인다. 오류는 글자 묶기 오류다.
    Result<void> SetSelection(InspectorNameShown&& shown) noexcept;
    // 이름을 고치는 처리기를 둔다. 다음 SetSelection부터 쓴다.
    void SetNameEditing(InspectorNameEditing&& editing) noexcept;
    // 처리기가 있고 지금 고칠 수 있다고 하는지다.
    bool CanEditName() const noexcept;
    // 이름 앞 클래스 아이콘을 보인다(47장 47.1절 — UE BuildObjectNameArea). types가 null이면
    // 아이콘이 없다(여럿을 골랐거나 World 객체가 아니다). 실패는 Warning이다.
    void SetClassIcon(TypeRegistry* types, TypeId type) noexcept;
    // 잠금 아이콘을 맞춘다(실패는 Warning).
    void SetLocked(bool locked) noexcept;
    void SetOnLockClicked(Delegate<void()>&& callback) noexcept;
    // 이름과 잠금 단추 사이에 content를 둔다(Docs/Design/RocksStrata 47.6.1절 7). 한 번만 부른다
    // (AlreadyExists). 오류: Initialize 전 NotReady, 할당 실패.
    Result<void> SetCustomContent(const SharedPtr<ui::Element>& content) noexcept;

    // 시험 접근자다.
    // 여럿을 골랐으면 "{Count} objects" 글이다.
    ui::TextLabel* NameLabel() const noexcept;
    ui::InlineEditableText* NameEditor() const noexcept;
    ui::Button* LockButton() const noexcept;
    ui::Frame* ClassIcon() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

protected:
    // 이름 칸은 푼 글을 쥐므로 언어가 바뀌면 다시 푼다.
    void ApplyTextContext(const ui::UiHostServices& host) noexcept override;

private:
    // 이름 칸에 shown_.name을 풀어 보인다(고치는 중이면 그대로 둔다).
    Result<void> ShowName() noexcept;
    Result<void> ShowNameToolTip() noexcept;
    void CommitName(StringView text, ui::TextCommitReason reason) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::HorizontalStack> stack_;
    SharedPtr<ui::Frame> classIcon_;
    ClassIconCache icons_;
    SharedPtr<ui::InlineEditableText> name_;
    SharedPtr<ui::TextLabel> count_;
    InspectorNameShown shown_;
    // 이름 칸에 보인 푼 글이다.
    String shownName_;
    String shownToolTip_;
    InspectorNameEditing editing_;
    // 쓰는 쪽 내용의 자리다(비어 있으면 크기가 없다).
    SharedPtr<ui::HorizontalStack> custom_;
    SharedPtr<ui::Button> lock_;
    SharedPtr<ui::Frame> lockIcon_;
    Delegate<void()> lockClicked_;
};

} // namespace rocks::editor
