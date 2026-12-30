#pragma once

#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiWidget/Text/WidgetFont.h>
#include <UiWidget/Text/WidgetTextCommitReason.h>
#include <UiWidget/Text/TextLayoutWidget.h>

namespace rocks::ui {

// 한 줄의 UTF-8 원문을 편집한다(UE UEditableText — Element는 UiFramework EditableText, UiToolkit
// 21.2절). 표시 문자열은 소유 WidgetTree의 셰이퍼를 사용한다. 속성은 Element가 없을 때도 값을
// 들고, Element가 있으면 그쪽으로 내린다. 사용자 편집은 Element 사건으로 받아 text 속성에 반영한다.
// SetText는 프로그램에 의한 교체이며, 사용자 입력으로 바뀔 때만 OnChanged를 보낸다.
// Enter로 입력을 확정하거나 포커스를 잃으면 OnCommitted가 현재 원문과 확정 사유를 전달한다.
// 콜백의 StringView는 호출 동안만 빌린다. 보관하려면 소유 문자열에 복사한다.
// errorText는 상자 있는 하위에만 보인다(Inspector — HideFields, 상자 하위가 ShowFields로 다시
// 보인다. EditorMetadata 2.12절).
ROCKS_CLASS(HideFields = "errorText")
class ROCKS_UIWIDGET_API EditableTextWidget : public TextLayoutWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit EditableTextWidget(Allocator& allocator) noexcept;
    Result<void> SetText(StringView text) noexcept;
    StringView GetText() const noexcept;
    // 본문이 비었을 때만 보이는 안내문이다. 복사·선택·IME 입력에는 포함되지 않는다.
    Result<void> SetHintText(const Text& hint) noexcept;
    const Text& HintText() const noexcept;
    // 상자형 편집기의 입력 영역 아래에 지역화한 오류를 표시한다. 빈 Text로 지운다.
    Result<void> SetError(const Text& message) noexcept;
    bool HasError() const noexcept;
    void SetSelectAllTextWhenFocused(bool enabled) noexcept;
    void SetSelectAllTextOnCommit(bool enabled) noexcept;
    // 포커스 시점의 내용을 Escape로 복원한다. 비밀번호의 원문은 편집 이력에 남기지 않는다.
    void SetRevertTextOnEscape(bool enabled) noexcept;
    void SelectAllText() noexcept;
    StringView SelectedText() const noexcept;
    void SetReadOnly(bool readOnly) noexcept;
    bool IsReadOnly() const noexcept;
    // IME가 글자를 조합하는 중인지다. 조합 중인 글자는 GetText에 없다. Element가 없으면 거짓이다.
    //
    // 사용 예(조합 중인 글자를 빼고 보내지 않는다):
    //   if (!input.IsComposing()) { Send(input.GetText()); }
    bool IsComposing() const noexcept;
    // 비밀번호는 화면에 가림 문자로 표시하고 복사·잘라내기와 편집 이력을 차단한다.
    Result<void> SetPassword(bool password) noexcept;
    bool IsPassword() const noexcept;
    Result<void> SetFontSize(float size) noexcept;
    // 글꼴(에셋·typeface·자간·기울임)을 바꾼다. 안내문도 같은 글꼴이다. 화면에 있으면 바로 다시
    // 셰이핑한다. 오류: ToFontStyle의 오류, 셰이핑 오류, 복사 실패 OutOfMemory(실패하면 앞 글꼴과
    // 글자를 둔다).
    Result<void> SetFont(const WidgetFont& font) noexcept;
    const WidgetFont& GetFont() const noexcept;
    // 사건은 리플렉션 이벤트다(Docs/Design/UiToolkit 21.5a절): C++는 TryAddLambda·TryAdd(native
    // 구독), 에셋·Sparks는 TryBind(리플렉션 함수)로 받는다. 글자는 발행마다 만든 사본이다.
    Event<const String&>& OnChanged() noexcept;
    Event<const String&, WidgetTextCommitReason>& OnCommitted() noexcept;

protected:
    TextLabel& ResolveTextLabel(Element& element) const noexcept override;
    virtual bool IsMultiline() const noexcept;
    virtual bool HasBox() const noexcept;
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;

private:
    // Element의 사용자 편집을 받는다(text 속성 갱신·통지 뒤 changed 발행).
    void OnEditedText(ObjectRegistry& objects, StringView text) noexcept;
    // Element의 확정을 받아 committed를 발행한다.
    void OnCommittedText(ObjectRegistry& objects, StringView text,
                         TextCommitReason reason) noexcept;
    Result<void> SetCaption(const Text& value, bool error) noexcept;
    ROCKS_PROPERTY(ReadOnly, Name = "text", Notify, Edit, Category = "Content") String text_;
    ROCKS_PROPERTY(ReadOnly, Name = "hintText", Notify, Edit, Category = "Content", MultiLine)
    Text hintText_;
    ROCKS_PROPERTY(ReadOnly, Name = "errorText", Notify, Edit, Category = "Content",
                   Help = "Message shown under the box; empty shows none.")
    Text errorText_;
    ROCKS_PROPERTY(ReadOnly, Name = "selectAllOnFocus", Notify, Edit, Category = "Behavior",
                   Advanced, DisplayName = "Select All Text When Focused")
    bool selectAllOnFocus_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "selectAllOnCommit", Notify, Edit, Category = "Behavior",
                   Advanced, DisplayName = "Select All Text On Commit")
    bool selectAllOnCommit_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "revertOnEscape", Notify, Edit, Category = "Behavior", Advanced,
                   DisplayName = "Revert Text On Escape")
    bool revertOnEscape_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "fontSize", Notify, Edit, Category = "Appearance", Min = 0,
                   ExclusiveMin)
    float fontSize_ = 16;
    ROCKS_PROPERTY(ReadOnly, Name = "font", Edit, Category = "Appearance") WidgetFont font_;
    ROCKS_PROPERTY(Name = "readOnly", Notify, Edit, Category = "Appearance",
                   DisplayName = "Is Read Only")
    bool readOnly_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "password", Notify, Edit, Category = "Appearance",
                   DisplayName = "Is Password")
    bool password_ = false;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "textChanged", Params = "text")
    Event<const String&> changed_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "textCommitted", Params = "text,reason")
    Event<const String&, WidgetTextCommitReason> committed_;
};

} // namespace rocks::ui
