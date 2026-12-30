#pragma once

#include <UiFramework/Text/Markdown/MarkdownView.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWidget/Core/Widget.h>
#include <UiWidget/Text/WidgetFont.h>

namespace rocks::ui {

// 마크다운 원문을 그리는 위젯이다(Docs/Design/UiToolkit 28.7절 — UE에 없음). 도움말 패널·패치
// 노트·퀘스트 설명처럼 긴 서식 글에 쓴다. UiFramework MarkdownView를 감싼다: 문법·모양·링크 규칙은
// MarkdownView 그대로다. selectable을 켜면 블록마다 읽기 전용 선택·복사가 되고 클립보드는
// WidgetTree의 Platform이다. 글자가 있으면 WidgetTree의 셰이퍼가 필요하다.
//
// 사용 예:
//   auto help = tree->ConstructWidget(objects, GeneratedType<MarkdownWidget>::Id(), "Help");
//   Text text = Loc("Help.Controls", "# Controls\n\n- **W** moves forward");
//   (void)widget->SetText(text);
ROCKS_CLASS()
class ROCKS_UIWIDGET_API MarkdownWidget final : public Widget {
    ROCKS_GENERATED_BODY()

public:
    explicit MarkdownWidget(Allocator& allocator) noexcept;

    const Text& GetText() const noexcept;
    // 원문을 바꾼다. 살아 있는 요소가 있으면 바로 다시 만들고, 실패하면(잘못된 UTF-8·크기 초과 등)
    // 앞 글을 그대로 두고 그 오류다.
    Result<void> SetText(const Text& markdown) noexcept;
    // 기본 글꼴 크기(96 DPI 포인트)다. 양의 유한수가 아니면 InvalidArgument다.
    Result<void> SetFontSize(float size) noexcept;
    float FontSize() const noexcept;
    // 문서 글꼴(에셋·typeface·자간·기울임)을 바꾼다. 제목은 그 글꼴의 Bold, 코드는 Mono다(글꼴에
    // 없으면 첫 entry). 오류: ToFontStyle의 오류, 다시 만들기 오류, 복사 실패 OutOfMemory(실패하면
    // 앞 글꼴과 글을 둔다).
    Result<void> SetFont(const WidgetFont& font) noexcept;
    const WidgetFont& GetFont() const noexcept;
    Result<void> SetSelectable(bool selectable) noexcept;
    bool IsSelectable() const noexcept;
    // 로캘이 바뀌었을 때 같은 원문으로 다시 만든다.
    Result<void> RefreshText() noexcept;
    void ReleaseElements() noexcept override;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "text", Notify, Edit, Category = "Content", MultiLine)
    Text text_;
    ROCKS_PROPERTY(ReadOnly, Name = "fontSize", Notify, Edit, Category = "Appearance", Min = 0,
                   ExclusiveMin)
    float fontSize_ = 16;
    ROCKS_PROPERTY(ReadOnly, Name = "font", Edit, Category = "Appearance") WidgetFont font_;
    ROCKS_PROPERTY(ReadOnly, Name = "selectable", Notify, Edit, Category = "Behavior",
                   Help = "Lets the user select and copy the text.")
    bool selectable_ = false;
    ROCKS_NATIVE() Allocator& allocator_;
    ROCKS_NATIVE() SharedPtr<TextShaper> shaper_;
};

} // namespace rocks::ui
