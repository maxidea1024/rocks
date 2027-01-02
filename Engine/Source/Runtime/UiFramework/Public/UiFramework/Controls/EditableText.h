#pragma once

#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/TextInputContext.h>
#include <UiCore/TextInputService.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/EditContextMenu.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Scrolling/GrabScroll.h>
#include <UiFramework/Text/CaretBlink.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

// 한 줄·여러 줄 글자 편집 Element다(UE SEditableText·SMultiLineEditableText — Docs/Design/UiToolkit
// 21.2절). 글자·선택·IME 조합·편집 이력을 스스로 든다. 셰이핑 결과의 UTF-8 클러스터 경계에서만
// 커서와 선택 끝을 움직인다.
//   - SetText는 프로그램에 의한 교체다. 이력을 지우고 onTextChanged를 보내지 않는다.
//   - 사용자 입력(타자·붙여 넣기·삭제·되돌리기·IME 확정·Escape 복원)으로 바뀔 때만 onTextChanged다.
//   - Enter(한 줄)나 초점 잃음이면 onTextCommitted가 지금 글자와 사유를 전달한다.
//   - 콜백의 StringView는 호출 동안만 빌린다. 콜백 안에서 SetText를 불러도 받은 글자는 유효하다.
//
// 텍스트 입력 문맥이다(19.2절). 초점을 받으면 창의 서비스에 Activate하고, 잃거나 소멸하면
// Deactivate한다. 조합 중의 글자는 미리보기 층(preview_)에만 있고 글자·편집 이력·변경 알림은
// EndComposition에서 한 번 바뀐다. 조합 중 선택(anchor_·caret_)은 미리보기 안 위치다.
//
// 바탕이 없는 편집기다. 상자 모양(바탕·여백·오류 표지)은 EditableTextBox가 이것을 담아 그린다
// (Docs/Design/UiToolkit 22.2절 — UE SEditableText ↔ SEditableTextBox).
//
// 사용 예:
//   auto name = SharedPtr<EditableText>::TryMake(allocator, allocator, shaper, platform,
//                                                /*multiline*/ false);
//   (void)name.Value()->Initialize("Untitled", 13);
//   name.Value()->SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
//       [](StringView text, TextCommitReason) noexcept { Rename(text); }));
class ROCKS_UIFRAMEWORK_API EditableText final : public Element, public TextInputContext {
    ROCKS_UI_ELEMENT(EditableText, Element)

public:
    // shaper가 없으면 빈 글자만 받는다(글자를 넣으면 NotReady).
    EditableText(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform,
                 bool multiline) noexcept;
    ~EditableText() noexcept override;

    // 글자 레이블 자식을 만들고 처음 글자로 셰이핑한다. 한 번만 부른다.
    // fontSize만 주면 호스트 기본 글꼴의 Regular다.
    Result<void> Initialize(StringView text, float fontSize) noexcept;
    Result<void> Initialize(StringView text, const FontStyle& font) noexcept;

    // 프로그램에 의한 교체다. 한 줄 편집에 줄바꿈이 있으면 InvalidArgument이고 바꾸지 않는다.
    Result<void> SetText(StringView text) noexcept;
    StringView GetText() const noexcept;
    // 본문이 비었을 때만 보이는 안내문이다. 복사·선택·IME 입력에는 포함되지 않는다.
    Result<void> SetHintText(const Text& hint) noexcept;
    const Text& HintText() const noexcept;
    // 글꼴을 바꾼다(안내문도 같은 글꼴이다). 조합 중이면 미리보기를 새 글꼴로 다시 셰이핑한다.
    // 크기가 0 이하이거나 유한하지 않은 값, 무효 외곽선은 InvalidArgument다. 실패하면 앞 글꼴
    // 그대로다.
    //
    // 글꼴 에셋을 아직 읽는 중이면 글자를 그리지 않는다(IsTextPending — Docs/Design/UiToolkit
    // 53.21.4절). 그동안 입력·붙여 넣기·전체 선택·고른 글 지우기·되돌리기는 되고, 글자 자리를
    // 알아야 하는 이동 키·고른 글이 없는 지우기·누름은 아무것도 바꾸지 않는다.
    //
    // 사용 예:
    //   (void)name->SetFont({.typeface = Typeface::First, .size = 24, .font = titleFontKey});
    Result<void> SetFont(const FontStyle& font) noexcept;
    const FontStyle& Font() const noexcept;
    // 크기만 바꾼다(SetFont와 같다).
    Result<void> SetFontSize(float size) noexcept;
    float FontSize() const noexcept;
    bool IsTextPending() const noexcept;
    // 비밀번호는 화면에 가림 문자로 표시하고 복사·잘라내기·편집 이력·IME를 막는다.
    Result<void> SetPassword(bool password) noexcept;
    bool IsPassword() const noexcept;
    // 읽기 전용은 조합을 버리고 IME를 끈다.
    void SetReadOnly(bool readOnly) noexcept;
    void SetSelectAllTextWhenFocused(bool enabled) noexcept;
    void SetSelectAllTextOnCommit(bool enabled) noexcept;
    // 초점 시점의 내용을 Escape로 복원한다. 비밀번호의 원문은 편집 이력에 남기지 않는다.
    void SetRevertTextOnEscape(bool enabled) noexcept;
    // 지금 글자를 Escape가 복원할 내용으로 바꾼다. 초점이 있는 동안 SetText로 새 값을 보인 뒤
    // 부른다. 부르지 않으면 Escape가 옛 값으로 되돌린다. 초점이 없으면 하는 일이 없다.
    void MarkRevertText() noexcept;
    // 편집을 그만두고 초점을 next로 옮긴다. 지금 글자를 FocusLost가 아니라 Cleared로 알리므로 받는
    // 쪽은 값을 적용하지 않는다(UE EFocusCause::Cleared → ETextCommit::OnCleared). 초점이 없거나
    // 트리에 붙지 않았으면 NotReady, next가 초점을 받지 못하면 Application::SetFocus의 오류이고
    // 초점은 그대로다.
    Result<void> EndEditing(Element& next) noexcept;
    // Escape가 복원할 내용을 text로 정한다. 확정을 받지 않고 친 글을 남길 때 확정 콜백 안에서
    // 부른다. Enter는 콜백을 부르기 전에 친 글을 복원할 내용으로 바꾸므로, 부르지 않으면 Escape가
    // 받지 않은 글에 머문다. 화면의 글자는 그대로다. 초점이 없거나 비밀번호면 하는 일이 없다.
    void SetRevertText(StringView text) noexcept;
    void SelectAllText() noexcept;
    // 비밀번호면 비어 있다.
    StringView SelectedText() const noexcept;
    bool IsMultiline() const noexcept;
    // 지금 초점을 가진 사용자가 있는지다(상자 바탕 선택용).
    bool IsFocused() const noexcept;
    // 편집 문맥 메뉴가 열려 있는지다(Docs/Design/UiToolkit 22.7a절 — 오른쪽 놓기·Shift+F10으로
    // 연다).
    bool IsContextMenuOpen() const noexcept;
    // 글자 영역 둘레의 내용 여백(왼쪽, 위, 오른쪽, 아래)이다. 여백도 이 Element의 영역이라 누르면
    // 편집기가 초점을 받는다 — EditableTextBox가 상자 여백을 여기로 넘긴다(22.2절). 음수·NaN은
    // InvalidArgument다.
    Result<void> SetContentPadding(Vec4 padding) noexcept;
    Vec4 ContentPadding() const noexcept;

    // 세로 스크롤(px)이다(Docs/Design/UiToolkit 22.7절). 값은 마지막 배치 기준이다(배치 전에는 0).
    // caret 따라가기는 caret이 움직이거나 글자가 바뀔 때만 다음 배치에서 한 번 한다 — 막대·휠로
    // 옮긴 스크롤은 다음 배치에도 남는다(UE PositionToScrollIntoView).
    float ScrollOffset() const noexcept;
    // 줄 배치 높이(px)다.
    float ContentHeight() const noexcept;
    // 글자가 보이는 높이(배치 높이 - 위·아래 내용 여백)다.
    float ViewHeight() const noexcept;
    // 세로 스크롤을 옮긴다. [0, max(0, ContentHeight - ViewHeight)]로 자르고 비유한 값은 무시한다.
    // 예: 스크롤 막대 onScrolled(fraction) -> SetScrollOffset(fraction * ContentHeight()).
    void SetScrollOffset(float offset) noexcept;
    // 편집기 배치 폭이 width(내용 여백 포함)일 때의 줄 배치 높이다. 줄 배치를 그 폭으로 바꾸므로
    // 실제로 놓을 폭으로만 부른다(상자가 스크롤 막대를 정할 때 — 22.7절). 배치 전이면 0이다.
    float MeasureContentHeight(float width) noexcept;
    // 스타일을 바꾼다(UE FEditableTextStyle). 부르지 않으면 활성 앱 스타일의 "NormalEditableText"
    // (없으면 DefaultEditableTextStyle)다(20.11절). 불투명도가 0–1 밖이면 InvalidArgument다.
    Result<void> SetStyle(const EditableTextStyle& style) noexcept;
    const EditableTextStyle& GetStyle() const noexcept;
    // 초점·읽기 전용이 바뀌면 부른다(상자가 바탕·전경을 다시 고른다).
    void SetOnStateChanged(Delegate<void()>&& callback) noexcept;
    // 두 통지는 빈 delegate로 끊는다. 통지 안에서 끊어도 된다(받는 쪽이 통지 안에서 사라질 때).
    void SetOnTextChanged(Delegate<void(StringView)>&& callback) noexcept;
    void SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>&& callback) noexcept;
    // 편집기가 키를 보기 전에 부른다(UE SEditableText OnKeyDownHandler — 31.2절). Handled를
    // 돌려주면 편집기는 그 키를 무시한다(제안 상자가 ↑·↓·Tab·Enter·Escape를 먼저 받는다). 초점을
    // 가진 사용자의 키만 온다.
    void SetOnKeyPreview(Delegate<KeyReply(const KeyEvent&)>&& preview) noexcept;
    // 글이 아닌 것도 받는 칸이 쓴다(UE에는 없다 — 22.7a절). 붙여 넣을 때 클립보드에 글이 없으면
    // 글 대신 paste를 부른다. 키와 문맥 메뉴가 같은 길이다. canPaste는 문맥 메뉴를 열 때 Paste를
    // 켤지 묻는다. 읽기 전용이면 부르지 않는다. 빈 delegate로 끊는다.
    //
    // 사용 예(그림을 붙이는 대화 칸):
    //   editor.SetPasteFallback(
    //       Delegate<bool()>::CreateLambda([]() noexcept { return HasClipboardImage(); }),
    //       Delegate<void()>::CreateRaw(this, &ChatBox::PasteImage));
    void SetPasteFallback(Delegate<bool()>&& canPaste, Delegate<void()>&& paste) noexcept;

    // 글자 레이블이다(배치 설정 — 줄바꿈·정렬 — 을 바꿀 때 쓴다). Initialize 뒤에만 부른다(전에는
    // assert). Initialize 전의 측정·배치·그리기는 빈 편집기로 다룬다.
    TextLabel& Label() const noexcept;
    // 조합을 버린다. 미리보기와 IME 조합이 함께 취소된다.
    void CancelComposition() noexcept;
    // 조합 중인 글자를 확정한다. GetText는 확정한 글자만 주므로, 초점이 옮겨지기 전에 글을 읽고
    // 닫는 화면이 먼저 부른다. 초점과 IME는 그대로다. 글자가 바뀌면 변경을 알린다. 조합 중이 아니면
    // 하는 일이 없다.
    //
    // 사용 예(입력란 밖을 누를 때 닫기):
    //   editor.CommitComposition();
    //   (void)name.TryAssign(editor.GetText());
    void CommitComposition() noexcept;
    // 거짓이면 IME를 끈다(조합은 버린다). 글자, 키, 모양은 그대로다. 입력란을 연 키를 아직 누르고
    // 있을 때처럼 잠시 쓴다. 처음에는 참이다.
    void SetInputMethodAllowed(bool allowed) noexcept;

    AccessibleRole GetAccessibleRole() const noexcept override;
    // 확정된 글자다. 비밀번호 칸은 글자 대신 표지만 준다.
    Result<void> GetAccessibleValue(AccessibleValue& value) const noexcept override;
    // 보이는 글 전체다. 조합 중이면 미리보기다. 비밀번호 칸은 거짓이다.
    Result<bool> GetAccessibleTextContent(AccessibleTextContent& content) const noexcept override;
    uint64 AccessibleTextRevision() const noexcept override;
    // SetText는 전체를 골라 친 것과 같다(되돌리기에 남고 변경을 알린다). 초점이 없으면 초점이 나갈
    // 때처럼 확정도 알린다(TextCommitReason::FocusLost). 읽기 전용이면 받지 않는다. SelectText와
    // RevealText는 읽기 전용이어도 받고, 비밀번호 칸은 받지 않는다. 조합 중에는 고르지 않는다.
    AccessibleActions GetAccessibleActions() const noexcept override;
    bool PerformAccessibleAction(AccessibleAction action,
                                 const AccessibleArgument& argument) noexcept override;
    // 이름을 정하지 않았으면 안내 문구가 이름이다.
    Text DefaultAccessibleText() const noexcept override;
    void ClearHistory() noexcept;
    void MoveCaret(usize pos, bool extend) noexcept;

    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    bool IsInteractable() const noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    const StyleBrush* FocusOutlineBrush() const noexcept override;
    void OnFocusReceived(uint32 user) noexcept override;
    void OnFocusLost(uint32 user) noexcept override;
    void OnFocusHolderEnabledChanged(uint32 user, bool enabled) noexcept override;
    void OnTextInputOwnerChanged(uint32 user, bool allowed) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    // 글자는 여백 안쪽 영역으로 자른다(UE는 여백을 바깥 테두리가 갖고 편집 텍스트가 제 영역에서
    // 자른다 — 스크롤한 글자가 상자 테두리 위로 나오지 않게).
    Geometry ClipGeometry() const noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;
    void ApplyStyles(const UiHostServices& host) noexcept override;
    // 글꼴 언어가 바뀌었으면(셰이퍼 세대) 보이는 글자(조합 중이면 미리보기, 비밀번호면 가림
    // 글자)를 새 글리프로 다시 셰이핑하고 빈 줄 높이를 다시 잰다(Docs/Design/Localization 9.3절
    // LZ3f4). 글자·선택·caret·편집 이력·변경 알림은 그대로다.
    void ApplyTextContext(const UiHostServices& host) noexcept override;

    // TextInputContext(UTF-16 위치 — 미리보기 중이면 미리보기 글자 기준이다).
    bool IsReadOnly() const noexcept override;
    bool AllowsInputMethod() const noexcept override;
    bool IsComposing() const noexcept override;
    uint32 GetTextLength() const noexcept override;
    void GetSelection(uint32& begin, uint32& length) const noexcept override;
    void SetSelection(uint32 begin, uint32 length) noexcept override;
    Result<void> GetText(uint32 begin, uint32 length, Array<char16_t>& out) const noexcept override;
    void SetText(uint32 begin, uint32 length, Span<const char16_t> text) noexcept override;
    Optional<uint32> GetCharacterIndexFromPoint(Vec2 window) const noexcept override;
    bool GetTextBounds(uint32 begin, uint32 length, Box2<float>& window) const noexcept override;
    bool GetScreenBounds(Box2<float>& window) const noexcept override;
    void BeginComposition() noexcept override;
    void UpdateCompositionRange(uint32 begin, uint32 length) noexcept override;
    void EndComposition() noexcept override;

private:
    struct Snapshot {
        String text;
        usize anchor;
        usize caret;
    };

    Result<SharedPtr<TextLabel>> AddHint(const Text& text, const FontStyle& font) noexcept;
    void PublishHint(SharedPtr<TextLabel> hint) noexcept;
    Result<void> ApplyStyle(const EditableTextStyle& style) noexcept;
    void NotifyStateChanged() noexcept;
    // 확정 글자로 셰이핑한다(조합 중이면 버린다).
    Result<void> Shape(StringView text, const FontStyle& font, bool password) noexcept;
    Result<void> ShapePassword(StringView text, const FontStyle& font) noexcept;
    // 글자를 셰이핑만 한다(조합 상태를 건드리지 않는다 — 미리보기용).
    Result<void> ShapeText(StringView text, const FontStyle& font, bool password) noexcept;
    // 레이블만 셰이핑한다(빈 줄·가림 글자·글자 — ShapeText와 글꼴 언어 변경의 공용). 성공하면
    // 셰이퍼 세대를 기억한다.
    Result<void> ShapeLabel(StringView text, const FontStyle& font, bool password) noexcept;
    // 조합 중이면 미리보기를 버리고 조합 전 선택으로 돌린 뒤 IME 조합을 취소한다.
    void AbandonComposition() noexcept;
    // 붙여 넣거나 IME가 넣는 글자의 줄바꿈을 맞춘다(CRLF·CR → LF, 한 줄이면 공백).
    Result<void> AppendInsertion(StringView text, StringBuilder<>& out) const noexcept;
    // 셰이핑하고 caret을 끝에 둔 뒤 글자를 바꾼다. next는 이전 글자가 된다.
    Result<void> ExchangeText(String& next) noexcept;
    usize ByteOffset(uint32 index) const noexcept;
    // [begin, end)이 보이게 조금만 스크롤한다. 다 들어가지 않으면 처음을 보인다.
    void RevealRange(usize begin, usize end) noexcept;
    // begin이 end보다 뒤면 아무것도 바꾸지 않는다.
    void Replace(usize begin, usize end, StringView insertion) noexcept;
    void Paste(usize begin, usize end, StringView text) noexcept;
    void RestoreHistory(bool redo) noexcept;
    void RememberFocusText() noexcept;
    bool RevertToFocusText() noexcept;
    // 사용자 변경을 알린다(받은 글자는 이 호출이 소유한 사본이다).
    void NotifyChanged(StringView text) noexcept;
    void Commit(TextCommitReason reason) noexcept;
    usize Adjacent(bool forward) const noexcept;
    // pos에서 클러스터 하나 옮긴 위치다.
    usize AdjacentFrom(usize pos, bool forward) const noexcept;
    // Ctrl+방향키가 멈출 위치다(UE ScanForWordBoundary — 한 글자 옮긴 뒤 줄 처음·끝·문서
    // 처음·끝이나 단어 시작까지). 비밀번호는 줄 처음·끝이다(단어 경계를 드러내지 않는다).
    usize WordStop(bool forward) const noexcept;
    usize PointerOffset(Vec2 point) const noexcept;

    // 포인터 선택 단위다(22.4절 — 한 번 누름은 클러스터, 두 번은 단어, 세 번은 줄).
    enum class SelectionUnit : uint8 {
        Cluster,
        Word,
        Line
    };

    // offset을 담는 단위 구간을 [begin, end)로 구한다(단어는 UE FTextLayout::GetWordAt 규칙 —
    // offset 뒤 경계에서 거꾸로 가며 공백이 아닌 글자가 있는 첫 구간, 비밀번호는 전체). 구할 수
    // 없으면 거짓이다.
    bool UnitAt(usize offset, SelectionUnit unit, usize& begin, usize& end) const noexcept;
    // 미리 구한 단어 경계(breaks — FindWordBoundaries 모양)로 offset의 단어를 구한다(UE GetWordAt).
    bool WordAt(Span<const usize> breaks, usize offset, usize& begin, usize& end) const noexcept;
    // 단위 선택을 [begin, end) 쪽으로 넓힌다(끌기 — 처음 고른 단위는 늘 포함한다).
    void ExtendUnitSelection(usize begin, usize end) noexcept;
    // caret 깜박임을 처음부터 다시 센다(22.5절).
    void MarkInteraction() noexcept;
    // 레이블을 빈 줄로 둔다(셰이퍼로 잰 글꼴 줄 높이 — 셰이퍼가 없거나 재지 못하면 글꼴 크기,
    // 22.5절). 글꼴을 아직 읽는 중이면 준비 중인 빈 글자다.
    Result<void> ShapeEmptyLine(const FontStyle& font) noexcept;
    // pos가 든 클러스터의 끝이다(이미 경계거나 글꼴을 기다리면 그대로).
    usize ClusterEndAt(usize pos) const noexcept;
    // 글꼴이 준비된 뒤 caret과 선택의 양 끝을 클러스터 경계에 맞춘다.
    void SnapSelectionToClusters() noexcept;
    // caret 폭(px)이다(UE CalculateCaretWidth — 줄 높이 기준).
    float CaretWidth() const noexcept;
    // 글의 위 끝이다. 한 줄이면 남는 높이의 가운데에 놓는다(UE SEditableTextBox — VAlign_Center).
    float TextTop() const noexcept;
    // 다음 배치에서 caret을 보이게 스크롤한다(22.7절).
    void RequestCaretInView() noexcept;
    // 스크롤을 [0, 내용 - 보이는 크기]로 자른다.
    void ClampScroll() noexcept;
    // Esc다: 고른 글자가 있으면 선택만 풀고, 없으면 초점을 받은 때의 글자로 되돌린다. 할 일이
    // 없으면 거짓이다(UE FSlateEditableTextLayout::HandleEscape).
    bool HandleEscape() noexcept;
    // 초점 잃음 처리다(문맥 메뉴가 열린 동안은 미룬다 — 22.7a절).
    void HandleFocusLost(uint32 user) noexcept;
    // 편집 명령이다(키와 문맥 메뉴가 함께 쓴다 — 사용자 편집이라 통지·이력이 있다).
    void CopySelection(bool cut) noexcept;
    void PasteClipboard() noexcept;
    void DeleteSelection() noexcept;
    void UndoEdit() noexcept;
    // 문맥 메뉴(22.7a절)를 편집기 안 local 자리에 연다. Application이 없거나 셰이퍼가 없으면 열지
    // 않는다.
    Result<void> OpenContextMenu(Vec2 local, FocusCause cause) noexcept;
    EditContextMenu::State MenuState() noexcept;
    void RunMenuCommand(EditMenuCommand command) noexcept;
    void OnContextMenuClosed() noexcept;
    // 창 좌표를 이 요소의 local 좌표로 바꾼다. 바꿀 수 없으면 거짓이다.
    bool ToLocal(Vec2 window, Vec2& local) const noexcept;
    // 오른쪽 단추 누름·끌기·놓기다(22.7a절).
    PointerReply OnRightPointer(const PointerEvent& event) noexcept;

    Allocator& allocator_;
    Array<Snapshot> undo_;
    Array<Snapshot> redo_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<TextLabel> label_;
    SharedPtr<TextLabel> hint_;
    String text_;
    Text hintText_;
    String focusText_;
    Delegate<void(StringView)> changed_;
    Delegate<void(StringView, TextCommitReason)> committed_;
    Delegate<void()> stateChanged_;
    Delegate<KeyReply(const KeyEvent&)> keyPreview_;
    Delegate<bool()> canPasteOther_;
    Delegate<void()> pasteOther_;
    EditableTextStyle style_ = DefaultEditableTextStyle();
    bool styleExplicit_ = false;
    bool canRevert_ = false;
    // 다음 초점 잃음이 Esc로 그만둔 것인지다(EndEditing).
    bool endingEdit_ = false;
    bool keepPointerSelection_ = false;
    usize pointerAnchor_ = 0;
    Platform platform_;
    Vec2 scroll_{};
    // 마지막 배치의 내용 크기(가로는 caret 폭 포함)와 보이는 크기다.
    Vec2 contentSize_{};
    Vec2 viewSize_{};
    bool followCaret_ = true;
    FontStyle font_{.size = 16};
    Vec4 padding_{};
    bool composing_ = false;
    // 보이는 글자가 바뀔 때마다 커진다(AccessibleTextRevision).
    uint64 shownRevision_ = 0;
    // 조합 중 보이는 글자 전체, 그 안의 조합 범위(byte), 조합 전 선택이다.
    String preview_;
    usize compositionBegin_ = 0;
    usize compositionEnd_ = 0;
    usize preCompositionAnchor_ = 0;
    usize preCompositionCaret_ = 0;
    // 초점 동안 활성인 창 텍스트 입력 서비스다(없으면 IME 글자가 Text 이벤트로 온다).
    SharedPtr<TextInputService> textInput_;
    usize anchor_ = 0;
    usize caret_ = 0;
    uint32 focusUser_ = 0;
    uint32 dragPointer_ = 0;
    uint32 dragUser_ = 0;
    PointerSource dragSource_ = PointerSource::Mouse;
    bool multiline_;
    bool password_ = false;
    bool readOnly_ = false;
    bool inputMethodAllowed_ = true;
    bool selectAllOnFocus_ = false;
    bool selectAllOnCommit_ = false;
    bool revertOnEscape_ = false;
    bool focused_ = false;
    bool dragging_ = false;
    // 지금 포인터 끌기의 선택 단위와 처음 고른 단위 구간이다.
    SelectionUnit dragUnit_ = SelectionUnit::Cluster;
    usize unitBegin_ = 0;
    usize unitEnd_ = 0;
    CaretBlink blink_;
    // 빈 줄 높이를 재지 못한 글꼴이다.
    Optional<FontStyle> failedEmptyLine_{};
    // 레이블을 마지막으로 셰이핑한 셰이퍼 세대다(TextShaper::ShapingGeneration — 다르면 글꼴
    // 언어가 바뀐 것이라 문구 적용 훅이 다시 셰이핑한다).
    uint64 shapedGeneration_ = 0;
    EditContextMenu contextMenu_;
    GrabScroll grab_;
};

} // namespace rocks::ui
