#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Interval.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <ToolElements/Code/CodeDiagnostic.h>
#include <ToolElements/Code/CodeDocument.h>
#include <ToolElements/Code/CodeHighlighter.h>
#include <ToolElements/Code/CodeIndentStyle.h>
#include <ToolElements/Code/CodeSearch.h>
#include <ToolElements/Code/CodeSearchStep.h>
#include <ToolElements/Editing/PointerGrip.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/CodeEditorStyle.h>
#include <UiCore/TextInputContext.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/EditContextMenu.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Scrolling/GrabScroll.h>
#include <UiFramework/Text/CaretBlink.h>

namespace rocks::ui {

class CodeDiagnostics;
class CodeLineLabels;
class CodeLineWidths;
class CodeTokenizer;
class MenuBuilder;
class TextInputService;
class TextLabel;
class TextShaper;
class UiTimer;
struct CodeEditPlan;
struct CodeLineLabel;

// 코드 글꼴 크기의 기본값과 Ctrl+휠의 범위다(UE CodeEditorFontSize).
inline constexpr float CodeDefaultFontSize = 9.0f;
inline constexpr float CodeMinFontSize = 6.0f;
inline constexpr float CodeMaxFontSize = 32.0f;
// 부모가 크기를 정하지 않을 때 원하는 크기다.
inline constexpr Vec2 CodeViewDefaultSize{480, 240};

// 소스 글을 보이고 고치는 요소다(Docs/Design/UiToolkit 53.13.4절 — UE SPCGCodeEditorTextBox).
// 보이는 줄만 셰이핑하므로 10만 줄 문서도 그대로 연다. 스크롤 막대와 찾기 칸은 CodeEditor가
// 붙인다.
//
//   - 글은 Document()로 읽고, 고치는 일은 여기 함수로 한다(되돌리기·선택·화면이 함께 움직인다).
//   - 사용자 편집·되돌리기·ReplaceMany로 글이 바뀔 때마다 onTextChanged가 온다. 글을 넘기지
//     않으므로 필요한 쪽이 Document()에서 읽는다. SetText는 알리지 않는다.
//   - 읽기 전용이어도 고르기·복사·스크롤은 된다.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto view = SharedPtr<CodeView>::TryMake(allocator, allocator, shaper, platform);
//   (void)view.Value()->Initialize({.tokenizer = hlslTokenizer});
//   (void)view.Value()->SetText(source);
//   view.Value()->SetOnApply(Delegate<void()>::CreateLambda([&]() noexcept {
//       String text(allocator);
//       if (view->Document().CopyText(text)) { Compile(text.View()); }
//   }));
class ROCKS_TOOLELEMENTS_API CodeView final : public Element, public TextInputContext {
    ROCKS_UI_ELEMENT(CodeView, Element)

public:
    struct Args {
        // 0이면 CodeDefaultFontSize다.
        float fontSize = 0;
        // 비우면 강조하지 않는다.
        SharedPtr<const CodeTokenizer> tokenizer{};
        CodeIndentStyle indent{};
        bool showLineNumbers = true;
        bool readOnly = false;
    };

    CodeView(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~CodeView() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나, 글꼴 크기가 음수·비유한이거나, 탭 폭이
    // 1–CodeMaxTabWidth 밖이면 InvalidArgument다. 다른 함수는 그 뒤에 부른다(전에는 NotReady이거나
    // 아무 일도 하지 않는다).
    Result<void> Initialize(const Args& args) noexcept;

    const CodeDocument& Document() const noexcept;
    // 글 전체를 바꾸고 되돌리기를 비운다. 선택과 스크롤은 처음으로 간다. 오류는
    // CodeDocument::SetText와 같다.
    Result<void> SetText(StringView text) noexcept;
    // SetText와 같되 스크롤과 선택을 지킨다(다시 만든 코드를 보이는 읽기 전용 화면). 새 글 밖이면
    // 가까운 자리로 맞추고, 초점이 있어도 caret을 따라 스크롤하지 않는다.
    Result<void> SetTextInPlace(StringView text) noexcept;
    // 여러 곳을 한 번에 바꾼다(되돌리기 한 칸, 알림 한 번). after는 바꾼 뒤의 선택이다. 읽기
    // 전용이어도 바꾼다. 오류는 CodeDocument::ReplaceMany와 같다.
    Result<void> ReplaceMany(Span<const CodeReplacement> replacements,
                             const CodeSelection& after) noexcept;
    // 할 것이 없으면 거짓이다. 읽기 전용이면 하지 않는다.
    bool Undo() noexcept;
    bool Redo() noexcept;
    // 고른 줄의 한 줄 주석을 켜고 끈다(Ctrl+/). 토큰기가 주석 글자를 모르거나 읽기 전용이면 하지
    // 않는다.
    bool CanToggleComment() const noexcept;
    void ToggleComment() noexcept;
    // 지금을 저장한 상태로 본다(Document().IsModified()).
    void MarkSaved() noexcept;

    const CodeSelection& Selection() const noexcept;
    // 문서 밖이면 가까운 자리로 맞춘다. caret이 화면 밖이면 그 줄이 가운데에 오게 스크롤한다.
    void Select(const CodeSelection& selection) noexcept;
    // position의 단어다. 단어가 없으면 비어 있다.
    Optional<CodeRange> WordAt(CodePosition position) const noexcept;

    // 찾기다(53.13.6절). 찾는 글을 바꿔도 선택은 그대로다. 오류는 CodeSearch::Set과 같다.
    Result<void> SetSearch(StringView query, CodeSearchOptions options = {}) noexcept;
    const CodeSearch& Search() const noexcept;
    // 찾은 자리를 고른다. 끝에서 처음으로 돈다. 찾은 자리가 없거나 조합 중이면 거짓이다.
    bool SelectMatch(CodeSearchStep step) noexcept;
    // 찾은 자리를 칠할지다(기본 끔).
    void SetShowMatches(bool show) noexcept;

    // 컴파일 결과를 밑줄과 줄 번호 칸의 표지로 보인다(53.13.7절). 앞의 목록을 대신하고 빈 목록이면
    // 지운다. 구간이 문서 밖이면 가까운 자리로 맞춘다. 고친 줄의 것은 사라지고 나머지는 줄을
    // 따라간다. 처음 부르면 줄 번호 칸에 표지 자리가 생긴다. 할당에 실패하면 전과 같다.
    Result<void> SetDiagnostics(Span<const CodeDiagnostic> diagnostics) noexcept;
    // 남아 있는 것이다. 문서 순서다.
    Span<const CodeDiagnostic> Diagnostics() const noexcept;

    Result<void> SetTokenizer(SharedPtr<const CodeTokenizer> tokenizer) noexcept;
    void SetReadOnly(bool readOnly) noexcept;
    void SetShowLineNumbers(bool show) noexcept;
    // 양의 유한수가 아니면 InvalidArgument다.
    Result<void> SetFontSize(float size) noexcept;
    float FontSize() const noexcept;
    // 부르지 않으면 활성 앱 스타일의 CodeEditorStyleName(없으면 DefaultCodeEditorStyle)이다.
    // IsValidCodeEditorStyle이 아니면 InvalidArgument다.
    Result<void> SetStyle(const CodeEditorStyle& style) noexcept;
    const CodeEditorStyle& Style() const noexcept;

    // 스크롤이다(로컬 픽셀, 마지막 배치 기준). 줄이 아주 많아도 정확하게 세로는 double이다.
    double ScrollTop() const noexcept;
    float ScrollLeft() const noexcept;
    double ContentHeight() const noexcept;
    float ContentWidth() const noexcept;
    // 글자가 보이는 크기다(줄 번호 칸 제외).
    Vec2 ViewSize() const noexcept;
    // 범위 안으로 자른다. 비유한 값은 무시한다.
    void SetScrollTop(double top) noexcept;
    void SetScrollLeft(float left) noexcept;

    float LineHeight() const noexcept;
    // 줄 번호와 진단 표지가 놓인 칸의 폭이다. 둘 다 없으면 0이다.
    float GutterWidth() const noexcept;
    // line의 번호가 그려지는 상자다(로컬 픽셀). 번호를 보이지 않거나 화면 밖이면 비어 있다.
    Optional<Box2<float>> LineNumberBox(usize line) const noexcept;
    // caret 상자다(로컬 픽셀). 아직 배치하지 않았으면 비어 있다.
    Optional<Box2<float>> CaretBox() const noexcept;
    // 로컬 자리에서 가장 가까운 문서 자리다.
    CodePosition PositionAt(Vec2 local) noexcept;

    bool IsFocused() const noexcept;
    bool IsContextMenuOpen() const noexcept;

    void SetOnTextChanged(Delegate<void()>&& callback) noexcept;
    // 초점을 잃을 때 부른다.
    void SetOnTextCommitted(Delegate<void(TextCommitReason)>&& callback) noexcept;
    // Alt+Enter다(UE ApplyChanges).
    void SetOnApply(Delegate<void()>&& callback) noexcept;
    // Ctrl+휠로 글꼴 크기가 바뀌면 부른다. 저장은 쓰는 쪽이 한다.
    void SetOnFontSizeChanged(Delegate<void(float)>&& callback) noexcept;
    // 찾은 자리나 선택이나 읽기 전용이 바뀔 때마다 부른다. CodeEditor가 찾기 칸을 맞추는 데 쓴다.
    void SetOnSearchChanged(Delegate<void()>&& callback) noexcept;

    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    bool IsInteractable() const noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    // 편집 칸이다. 글 전체를 값으로 내주지는 않는다(큰 글을 읽을 때마다 복사하지 않게).
    AccessibleRole GetAccessibleRole() const noexcept override;
    // 화면에 보이는 줄만 준다. 조합 중이면 그 줄은 미리보기다.
    Result<bool> GetAccessibleTextContent(AccessibleTextContent& content) const noexcept override;
    uint64 AccessibleTextRevision() const noexcept override;
    // SelectText와 RevealText를 받는다. 조합 중에는 고르지 않는다.
    AccessibleActions GetAccessibleActions() const noexcept override;
    bool PerformAccessibleAction(AccessibleAction action,
                                 const AccessibleArgument& argument) noexcept override;
    const StyleBrush* FocusOutlineBrush() const noexcept override;
    void OnFocusReceived(uint32 user) noexcept override;
    void OnFocusLost(uint32 user) noexcept override;
    void OnFocusHolderEnabledChanged(uint32 user, bool enabled) noexcept override;
    void OnTextInputOwnerChanged(uint32 user, bool allowed) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    void ApplyStyles(const UiHostServices& host) noexcept override;
    void ApplyTextContext(const UiHostServices& host) noexcept override;

    // TextInputContext다. 문맥의 글은 caret이 있는 줄 하나다(53.13.4절). 여러 줄을 골랐으면 선택을
    // 지우고 앞뒤를 이은 줄로 보인다 — 조합을 시작하면 실제로 그 줄이 된다.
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

    // 방금 배치가 caret을 따라갔으면 다음 배치도 따라간다. 스크롤 막대가 생겨 화면이 줄어든 틀
    // (CodeEditor)이 다시 배치하기 전에 부른다.
    void FollowCaretAgain() noexcept;

private:
    // 끌어서 고르는 단위다.
    enum class DragUnit : uint8 {
        Character,
        Word,
        // 줄의 글자다(세 번 누름).
        Line,
        // 줄바꿈까지 든 줄이다(줄 번호 칸).
        FullLine
    };

    void OnDocumentChanged(const CodeChange& change) noexcept;
    void Refresh() noexcept;
    void UseStyle(const CodeEditorStyle& style) noexcept;
    // 글꼴을 재고 바뀌었으면 줄을 다시 셰이핑하게 한다.
    Result<void> UpdateMetrics() noexcept;
    // 밀린 강조를 한 몫 하고, 남으면 프레임 타이머가 이어서 한다.
    void UpdateHighlight() noexcept;
    // 강조 한 몫이다. 더 할 것이 남았으면 참이다(실패하면 로그를 남기고 거짓).
    bool AdvanceHighlight() noexcept;
    // 배치 전이면 글꼴을 먼저 잰다. 셰이핑하지 못하면 null이다.
    const CodeLineLabel* LineLabel(usize line) noexcept;
    // 화면에 걸친 첫 줄과 마지막 줄의 다음이다. 글꼴을 잰 뒤에만 부른다.
    usize FirstVisibleLine() const noexcept;
    usize VisibleLineEnd() const noexcept;
    void ShapeVisibleLines() noexcept;
    Result<void> PlaceLines() noexcept;
    void FollowCaret() noexcept;
    void ClampScroll() noexcept;
    // 글자 영역의 왼쪽이다.
    float TextLeft() const noexcept;
    float LineTop(usize line) const noexcept;
    bool IsLineVisible(usize line) const noexcept;
    // caret의 자리다. 조합 중이면 미리보기 안이다.
    CodePosition CaretPosition() const noexcept;
    SharedPtr<Element> SelfRef() const noexcept;

    // 편집(CodeViewEdit.cpp)
    void ReplaceRange(const CodeRange& range, StringView text, CodeEditKind kind) noexcept;
    void ReplaceSelection(StringView text, CodeEditKind kind) noexcept;
    bool RestoreHistory(bool redo) noexcept;
    void NotifyChanged() noexcept;
    void CopySelection(bool cut) noexcept;
    void PasteClipboard() noexcept;
    void SelectAll() noexcept;
    void DeleteBackward(bool word) noexcept;
    void DeleteForward(bool word) noexcept;
    // caret을 옮긴다(글자 가운데면 그 글자 뒤로). extend면 선택을 넓힌다.
    void MoveCaret(CodePosition position, bool extend) noexcept;
    void SetSelectionTo(const CodeSelection& selection, bool follow) noexcept;
    // 가로 위치를 기억하며 줄을 옮긴다.
    void MoveLines(int64 lines, bool extend) noexcept;
    void MovePage(bool down, bool extend) noexcept;
    // 글자(클러스터) 하나 뒤·앞이다. 줄 끝에서는 다음 줄로 넘어간다.
    CodePosition Adjacent(CodePosition position, bool forward) noexcept;
    // position이 글자 가운데면 그 글자 뒤다(넣은 글자가 다음 글자와 합쳐졌을 때).
    CodePosition Snap(CodePosition position) noexcept;
    CodePosition WordStop(CodePosition position, bool forward) noexcept;
    // 줄의 첫 글자와 줄 처음을 번갈아 준다.
    CodePosition HomeStop() const noexcept;
    bool UnitAt(CodePosition position, DragUnit unit, CodeRange& range) const noexcept;

    // 들여쓰기·괄호(CodeViewTyping.cpp)
    void ApplyPlan(const Result<void>& planned, const CodeEditPlan& plan) noexcept;
    void InsertNewLine() noexcept;
    void PressTab(bool shift) noexcept;
    // 친 괄호를 처리했으면 참이다. 거짓이면 보통 글자처럼 넣는다.
    bool TypeBracket(char32_t point) noexcept;
    // range 자리에 open을 치면 close도 함께 넣어야 하는지다.
    bool NeedsClosing(const CodeRange& range, char open, char close) const noexcept;
    // caret이 빈 괄호 쌍 사이면 둘 다 지운다.
    bool EraseBracketPair() noexcept;

    // 입력(CodeViewInput.cpp)
    void HandleFocusLost(uint32 user) noexcept;
    // Ctrl(macOS Cmd)을 누른 글자 키다.
    KeyReply OnCommandKey(input::Key key, bool shift) noexcept;
    PointerReply OnWheel(const PointerEvent& event) noexcept;
    PointerReply OnRightPointer(const PointerEvent& event) noexcept;
    void BeginDrag(const PointerEvent& event, Vec2 local) noexcept;
    void DragTo(Vec2 local) noexcept;
    void EndDrag() noexcept;
    // local이 글자 영역 밖으로 나간 거리다. 줄 번호 칸을 끌 때 가로는 늘 0이다.
    Vec2 DragOvershoot(Vec2 local) const noexcept;
    // 화면 밖으로 끄는 동안 스크롤을 잇는다.
    void UpdateDragScroll(Vec2 window) noexcept;
    void ContinueDragScroll(double seconds) noexcept;
    void ShowContextMenu(Vec2 local, FocusCause cause) noexcept;
    EditContextMenu::State MenuState() noexcept;
    // 변경 적용과 주석 켜고 끄기를 더한다(UE와 같다).
    void ExtendMenu(MenuBuilder& menu) noexcept;
    void RunMenuCommand(EditMenuCommand command) noexcept;
    void OnContextMenuClosed() noexcept;

    // 찾기(CodeViewSearch.cpp)
    void NotifySearchChanged() noexcept;

    // 진단(CodeViewDiagnostics.cpp)
    // line에서 밑줄 칠 가로 구간이다(글자 영역의 로컬 픽셀).
    Interval<float> DiagnosticSpan(const CodeLineLabel& item,
                                   const CodeDiagnostic& diagnostic) const noexcept;
    // 로컬 자리의 진단 번호를 심한 것부터 준다.
    void FindDiagnostics(Vec2 local, Array<usize>& out) noexcept;
    void UpdateHover(Optional<Vec2> local) noexcept;
    Result<SharedPtr<Element>> MakeHoverToolTip() noexcept;
    Result<void> PaintDiagnostics(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintMarkers(PaintList& list, int32 layer) const noexcept;
    ColorRef DiagnosticColor(CodeDiagnosticSeverity severity) const noexcept;

    // 접근성(CodeViewAccessibility.cpp)
    // 화면에 보이는 줄의 글이다. 조합하는 줄은 미리보기다.
    StringView ShownLine(usize line) const noexcept;
    // 판독기가 준 위치(firstLine 줄부터 센 UTF-16)를 문서 자리로 바꾼다.
    CodePosition FromAccessible(uint32 firstLine, uint32 offset) const noexcept;
    // range가 보이게 조금만 스크롤한다. 다 들어가지 않으면 처음을 보인다.
    void RevealRange(const CodeRange& range) noexcept;

    // 그리기(CodeViewPaint.cpp)
    Result<void> PaintMatches(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintSelection(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintLineSelection(PaintList& list, const CodeLineLabel& item, usize begin,
                                    usize end, bool lineBreak, LinearColor color,
                                    int32 layer) const noexcept;
    Result<void> PaintComposition(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintGutter(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintLineNumbers(PaintList& list, int32 layer) const noexcept;

    // IME(CodeViewComposition.cpp)
    // 문맥의 글이다. 이어야 하면 scratch에 만든다.
    StringView ContextText(String& scratch) const noexcept;
    // 문맥의 byte 자리를 문서 자리로 바꾼다.
    // 지운 선택의 자리는 after면 선택 뒤, 아니면 선택 앞이다.
    CodePosition FromContext(usize offset, bool after) const noexcept;
    // 창 좌표 상자로 바꾼다.
    Box2<float> ToWindow(const Box2<float>& local) const noexcept;
    // 여러 줄 선택을 조합 동안 치우고 되살린다. 진단은 지우지 않고 가린다.
    Result<void> HoldLines(const CodeRange& range) noexcept;
    void RestoreLines() noexcept;
    void AbandonComposition() noexcept;
    void CommitCompositionForPointer() noexcept;
    void ActivateTextInput() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    CodeDocument document_;
    CodeHighlighter highlighter_;
    CodeSearch search_;
    bool showMatches_ = false;
    UniquePtr<CodeDiagnostics> diagnostics_;
    // 포인터가 가리키는 진단이다. 툴팁이 보인다.
    Array<usize> hovered_;
    // 편집기 위 포인터의 로컬 자리다. 밖이면 비어 있다.
    Optional<Vec2> hoverPoint_{};
    // 조합이 줄을 치우거나 되살리는 중이다(편집이 아니다).
    bool movingHeldLines_ = false;
    CodeEditorStyle style_;
    bool styleExplicit_ = false;
    UniquePtr<CodeLineLabels> labels_;
    UniquePtr<CodeLineWidths> widths_;
    // "0123456789"를 셰이핑한 것이다. 글꼴 크기를 재고 줄 번호를 그린다.
    SharedPtr<TextLabel> digits_;

    float fontSize_ = CodeDefaultFontSize;
    CodeIndentStyle indent_{};
    bool showLineNumbers_ = true;
    bool readOnly_ = false;
    // 마지막으로 잰 글꼴 크기와 셰이퍼 세대다.
    float measuredSize_ = 0;
    uint64 measuredGeneration_ = 0;
    float lineHeight_ = 0;
    float cellWidth_ = 0;

    CodeSelection selection_{};
    // ↑·↓가 돌아올 가로 위치다.
    Optional<float> goalX_{};
    double scrollTop_ = 0;
    float scrollLeft_ = 0;
    float contentWidth_ = 0;
    // 지금 글과 글꼴에서 실제로 셰이핑해 본 가장 넓은 줄이다.
    float widestShown_ = 0;
    Vec2 viewSize_{};
    bool followCaret_ = false;
    // 마지막 배치가 caret을 따라갔다.
    bool followedCaret_ = false;
    // 따라간 자리가 화면 밖이면 가운데에 놓는다.
    bool centerCaret_ = false;

    bool focused_ = false;
    uint32 focusUser_ = 0;
    CaretBlink blink_;
    EditContextMenu contextMenu_;
    GrabScroll grab_;
    bool dragging_ = false;
    PointerGrip grip_{};
    DragUnit dragUnit_ = DragUnit::Character;
    CodeRange dragOrigin_{};
    Vec2 dragWindow_{};
    SharedPtr<UiTimer> dragTimer_;
    SharedPtr<UiTimer> highlightTimer_;

    // 초점 동안 활성인 창의 텍스트 입력 서비스다.
    SharedPtr<TextInputService> textInput_;
    bool composing_ = false;
    // 조합하는 줄의 글 전체와 그 줄, 그 안의 조합 범위와 선택(byte)이다.
    String preview_;
    usize previewLine_ = 0;
    usize compositionBegin_ = 0;
    usize compositionEnd_ = 0;
    usize previewAnchor_ = 0;
    usize previewCaret_ = 0;

    Delegate<void()> textChanged_;
    Delegate<void(TextCommitReason)> committed_;
    Delegate<void()> apply_;
    Delegate<void(float)> fontSizeChanged_;
    Delegate<void()> searchChanged_;
};

} // namespace rocks::ui
