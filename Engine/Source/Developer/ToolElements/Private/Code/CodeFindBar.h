#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Localization/Loc.h>
#include <ToolElements/Code/CodeFindMode.h>
#include <ToolElements/Code/CodeRange.h>
#include <ToolElements/Code/CodeSearchOptions.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SearchResultInfo.h>

namespace rocks::ui {

class ActionButton;
class Button;
class CheckBox;
class CodeView;
class EditableText;
class EditableTextBox;
class Frame;
class SearchBox;
class TextLabel;
class TextShaper;

// 코드 편집기 위쪽의 찾기·바꾸기·줄 이동 칸이다(Docs/Design/UiToolkit 53.13.6절). CodeEditor가
// 만들어 두고, 닫혀 있으면 배치하지 않는다. 찾는 일은 CodeView가 한다.
class ROCKS_TOOLELEMENTS_API CodeFindBar final : public Element {
    ROCKS_UI_ELEMENT(CodeFindBar, Element)

public:
    CodeFindBar(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform,
                SharedPtr<CodeView> view) noexcept;
    ~CodeFindBar() noexcept override;

    // 부품을 만든다. 한 번만 부른다. onClose는 닫기 단추를 누른 사용자를 알린다.
    Result<void> Initialize(Delegate<void(uint32)>&& onClose) noexcept;

    // 닫기 단추의 알림을 바꾼다. 비우면 알리지 않는다.
    void SetOnClose(Delegate<void(uint32)>&& onClose) noexcept;

    CodeFindMode Mode() const noexcept;
    // mode를 보이고 user의 초점을 첫 칸에 준다. Closed면 접기만 한다.
    void SetMode(CodeFindMode mode, uint32 user) noexcept;
    // 마지막에 찾은 글(없으면 고른 글)로 다음·이전 자리를 고른다. 칸이 닫혀 있어도 된다.
    void Step(bool forward) noexcept;
    // 고른 글이나 caret의 단어를 찾는 글로 삼고 다음 자리를 고른다.
    void FindSelected() noexcept;
    // 글자 칸에서 IME 조합 중이면 참이다. 그동안 키는 IME의 것이다.
    bool IsComposing() const noexcept;

    SearchBox& Search() const noexcept;
    EditableTextBox& Replacement() const noexcept;
    EditableTextBox& LineNumber() const noexcept;
    CheckBox& MatchCase() const noexcept;
    CheckBox& WholeWord() const noexcept;
    ActionButton& ReplaceButton(bool all) const noexcept;
    Button& CloseButton() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           KeyChord chord) noexcept override;

private:
    // 켜고 끄는 그림 단추다.
    struct Toggle {
        SharedPtr<CheckBox> box;
        SharedPtr<Frame> icon;
        VectorImageKey image{};
    };

    // 가로 한 줄이다. fill이 남는 폭을 쓴다.
    struct Row {
        Element* leading = nullptr;
        Element* fill = nullptr;
        Span<Element* const> trailing{};
    };

    Result<void> MakeToggle(Toggle& toggle, VectorImageKey image, const Text& toolTip,
                            bool CodeSearchOptions::* option) noexcept;
    Result<SharedPtr<ActionButton>> MakeButton(const Text& text, const Text& toolTip,
                                               void (CodeFindBar::*run)() noexcept) noexcept;
    Result<SharedPtr<EditableTextBox>> MakeBox(const Text& hint) noexcept;
    Result<void> MakeClose() noexcept;
    // 지금 보이는 줄들을 위에서부터 준다.
    template <typename Visit>
    void VisitRows(Visit&& visit) const noexcept;
    Result<void> ArrangeRow(const Row& row, float top, float height) noexcept;

    bool HandleKey(uint32 user, const input::InputEvent& event, const KeyChord& chord) noexcept;
    void SetOption(const Toggle& toggle, bool CodeSearchOptions::* option, bool enabled) noexcept;
    void ShowToggle(const Toggle& toggle, bool enabled) noexcept;
    // 칸의 글과 방식을 편집기에 넘긴다.
    bool ApplySearch() noexcept;
    void SearchAsTyped() noexcept;
    // 한 줄 선택을 찾는 글로 채운다.
    bool FillFrom(const CodeRange& range) noexcept;
    void Replace() noexcept;
    void ReplaceAll() noexcept;
    void GoToLine(uint32 user) noexcept;
    void ShowLineNumber() noexcept;
    void OnSearchChanged() noexcept;
    float Gap() const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    SharedPtr<CodeView> view_;
    CodeFindMode mode_ = CodeFindMode::Closed;
    CodeSearchOptions options_{};
    Optional<SearchResultInfo> shown_{};

    SharedPtr<SearchBox> search_;
    Toggle matchCase_;
    Toggle wholeWord_;
    SharedPtr<Button> close_;
    SharedPtr<EditableTextBox> replacement_;
    SharedPtr<ActionButton> replace_;
    SharedPtr<ActionButton> replaceAll_;
    SharedPtr<TextLabel> lineLabel_;
    SharedPtr<EditableTextBox> lineNumber_;
    Delegate<void(uint32)> closed_;
};

} // namespace rocks::ui
