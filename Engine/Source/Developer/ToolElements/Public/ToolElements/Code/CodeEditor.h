#pragma once

#include <ToolElements/Code/CodeFindMode.h>
#include <ToolElements/Code/CodeView.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class CodeFindBar;
class ScrollBar;
class TextShaper;

// 스크롤 막대와 찾기 칸이 붙은 코드 편집기다(Docs/Design/UiToolkit 53.13.6절 — UE
// SPCGCodeEditorTextBox). 글을 읽고 고치는 일과 알림은 View()로 한다.
//
//   Ctrl+F 찾기, Ctrl+H 바꾸기, Ctrl+G 줄 이동, F3·Shift+F3 다음·이전, Ctrl+F3 고른 글 찾기,
//   Escape 칸 닫기.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto editor = SharedPtr<CodeEditor>::TryMake(allocator, allocator, shaper, platform);
//   (void)editor.Value()->Initialize({.tokenizer = hlslTokenizer});
//   (void)editor.Value()->View().SetText(source);
//   editor.Value()->View().Select(CodeSelection::At({errorLine, 0}));   // 오류 줄로
class ROCKS_TOOLELEMENTS_API CodeEditor final : public Element {
    ROCKS_UI_ELEMENT(CodeEditor, Element)

public:
    CodeEditor(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~CodeEditor() noexcept override;

    // 한 번만 부른다(AlreadyExists). 다른 함수는 그 뒤에 부른다. 오류는 CodeView::Initialize와
    // 같다.
    Result<void> Initialize(const CodeView::Args& args) noexcept;
    // SetOnSearchChanged는 이 편집기가 쓴다.
    CodeView& View() const noexcept;
    // CodeView::SetStyle과 같고 찾기 칸도 함께 바꾼다.
    Result<void> SetStyle(const CodeEditorStyle& style) noexcept;

    CodeFindMode FindMode() const noexcept;
    // 칸을 열고 user의 초점을 준다. Closed면 닫고 초점을 편집기로 돌린다. 읽기 전용이면 Replace는
    // 열지 않고 거짓이다.
    bool OpenFind(CodeFindMode mode, uint32 user) noexcept;
    // 마지막에 찾은 글의 다음·이전 자리를 고른다(F3).
    void FindNext(bool forward) noexcept;

    // 시험이 본다.
    CodeFindBar& FindBar() const noexcept;
    ScrollBar& Bar(bool horizontal) const noexcept;

    SharedPtr<Element> FocusDelegate() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           KeyChord chord) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;

private:
    // 넘치는 축이다.
    struct Overflow {
        bool vertical = false;
        bool horizontal = false;
        bool operator==(const Overflow&) const noexcept = default;
    };

    Result<SharedPtr<ScrollBar>> MakeBar(bool horizontal) noexcept;
    // area에 놓았을 때 어느 축이 넘치는지다.
    Overflow Measure(Vec2 area) const noexcept;
    Result<void> ArrangeBar(ScrollBar& bar, bool visible, Vec2 at, Vec2 size, double offset,
                            double view, double content) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    SharedPtr<CodeView> view_;
    SharedPtr<CodeFindBar> find_;
    SharedPtr<ScrollBar> vertical_;
    SharedPtr<ScrollBar> horizontal_;
    // 지금 보이는 막대다.
    Overflow overflow_{};
};

} // namespace rocks::ui
