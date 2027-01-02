#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class EditableTextBox;
class ErrorReporter;
class Frame;
class ScrollView;
class TextShaper;

// 제안 상자 값이다(UE SSuggestionTextBox: 목록 최대 높이 250, 팝업 여백 2).
inline constexpr float SuggestionListMaxHeight = 250;

// 제안 상자다(Docs/Design/UiToolkit 31.7절 — UE SSuggestionTextBox 199–419행): 편집 상자 + 아래
// 제안 팝업(초점은 상자에 남는다). 글자가 바뀌면 onShowingSuggestions로 목록을 채우고(비면 닫는다 —
// 빈 글자는 콜백 없이 닫는다), 입력과 같은 자리를 모두 강조한다. 팝업이 열려 있으면 ↑·↓가 고름을
// 옮기며 상자 글자를 그 제안으로 바꾸고 끝 다음은 원문을 되살린다(Rocks 개선 — UE는 목록 고름만
// 지운다). Tab은 고른 제안으로 확정하고 없으면 첫 제안을 고르기만 한다. Enter는
// commitOnSuggestionSelected이고 고른 제안이 있으면 그것으로, 아니면 지금 글자로 확정한다. Escape는
// 팝업을 닫고 원문으로 돌린다. 팝업이 닫혀 있으면 ↑·↓가 onShowingHistory 이력을 열고 ↑는 마지막·↓는
// 처음을 고른다. 확정은 매번 onTextCommitted로 정확히 한 번 알리고 팝업을 닫는다(UE는 팝업 확정에서
// 알리지 않는다 — 개선). 키는 EditableText::SetOnKeyPreview로 편집기보다 먼저 받는다.
//
// 사용 예:
//   auto box = SharedPtr<SuggestionTextBox>::TryMake(allocator, allocator, shaper, platform);
//   (void)box.Value()->Initialize({.onShowingSuggestions = ...});
class ROCKS_UIFRAMEWORK_API SuggestionTextBox final : public Element {
    ROCKS_UI_ELEMENT(SuggestionTextBox, Element)

public:
    using SuggestionFactory = Delegate<void(StringView, Array<String>&)>;
    using HistoryFactory = Delegate<void(Array<String>&)>;
    using CommitHandler = Delegate<void(StringView, TextCommitReason)>;
    using SuggestionToolTip = Delegate<Text(StringView)>;
    struct Args {
        StringView text{};
        // 0이면 NormalFontSize다.
        float fontSize = 0;
        bool commitOnSuggestionSelected = false;
        // EditableTextBox 인자다(UE SSuggestionTextBox SelectAllTextOnCommit·RevertTextOnEscape).
        // Escape는 팝업이 열려 있으면 입력한 원문으로, revertTextOnEscape면 초점을 받은 때의 글자로
        // 돌린다.
        bool selectAllTextOnCommit = false;
        bool revertTextOnEscape = false;
        // 제안 팝업 자리다(UE SuggestionListPlacement — 창 아래쪽 입력 줄은 Above).
        MenuPlacement listPlacement = MenuPlacement::Below;
        // 제안 행의 글꼴이다. 비우면 fontSize의 기본 글꼴이다(콘솔은 Mono 9).
        Optional<FontStyle> listFont{};
        // 0보다 크면 목록 높이가 제안 수와 상관없이 이 값이다 — 치는 동안 목록이 커졌다 작아졌다
        // 하지 않는다(콘솔은 250). 0이면 내용 높이를 따르고 SuggestionListMaxHeight를 넘지 않는다.
        float listHeight = 0;
        // 목록의 최소 폭이다(콘솔은 300).
        float listMinWidth = 0;
        // 제안 하나의 설명이다. 행 툴팁으로 보인다. 빈 Text를 돌려주면 그 행에는 툴팁이 없다.
        SuggestionToolTip toolTipFor{};
        // 이 상자의 키 처리보다 먼저 키 사건(누름·뗌·글자)을 본다. 참이면 그 사건을 삼킨다(UE
        // SConsoleInputBox OnKeyCharHandler — 콘솔 키 `~`가 글자로 들어가지 않게 한다). 조합 중의
        // 키는 IME 몫이라 보이지 않는다.
        Delegate<bool(const KeyEvent&)> onKeyPreview{};
        SuggestionFactory onShowingSuggestions{};
        HistoryFactory onShowingHistory{};
        Delegate<void(StringView)> onTextChanged{};
        CommitHandler onTextCommitted{};
    };

    // platform은 편집 상자의 클립보드다.
    SuggestionTextBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                      Platform platform) noexcept;
    ~SuggestionTextBox() noexcept override;

    // 한 번만 부른다(AlreadyExists). 실패는 EditableTextBox 초기화와 같다. 목록 크기가 음수거나
    // 유한하지 않으면 InvalidArgument다.
    Result<void> Initialize(Args&& args) noexcept;
    // 프로그램 변경이다(알리지 않고 팝업을 닫는다).
    Result<void> SetText(StringView text) noexcept;
    StringView GetText() const noexcept;
    bool IsShowingSuggestions() const noexcept;
    Span<const String> Suggestions() const noexcept;
    // 고른 제안 자리다(없으면 −1).
    int32 SelectedSuggestion() const noexcept;
    EditableTextBox* Box() const noexcept;
    // 제안 팝업의 행이다(열려 있지 않으면 nullptr — 시험).
    Element* SuggestionRow(usize index) const noexcept;
    // 오류 표시를 넘긴다(EditableTextBox::SetErrorReporter).
    Result<void> SetErrorReporter(SharedPtr<ErrorReporter> reporter) noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    KeyReply PreviewKey(const KeyEvent& key) noexcept;
    void HandleTextChanged(StringView text) noexcept;
    void ShowList() noexcept;
    void CloseList() noexcept;
    void ApplySelection() noexcept;
    void CommitSuggestion(usize index) noexcept;
    void SetEditorText(StringView text) noexcept;
    Result<SharedPtr<Element>> MakeList() noexcept;
    void UpdateRowHighlight() noexcept;
    // 고른 행을 목록 안에 보이게 한다(UE RequestScrollIntoView — 긴 제안·이력).
    void RevealSelection() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    SharedPtr<EditableTextBox> box_;
    SharedPtr<MenuAnchor> anchor_;
    Array<String> suggestions_;
    Array<SharedPtr<Frame>> rows_;
    // 열린 목록의 스크롤 영역이다(닫히면 사라진다).
    WeakPtr<ScrollView> list_;
    String original_;
    int32 selected_ = -1;
    float fontSize_ = 0;
    FontStyle listFont_{};
    float listHeight_ = 0;
    float listMinWidth_ = 0;
    bool commitOnSelect_ = false;
    bool revertOnEscape_ = false;
    bool ignoreChanges_ = false;
    Delegate<bool(const KeyEvent&)> onKeyPreview_;
    SuggestionToolTip toolTipFor_;
    SuggestionFactory onShowingSuggestions_;
    HistoryFactory onShowingHistory_;
    Delegate<void(StringView)> onTextChanged_;
    CommitHandler onTextCommitted_;
};

} // namespace rocks::ui
