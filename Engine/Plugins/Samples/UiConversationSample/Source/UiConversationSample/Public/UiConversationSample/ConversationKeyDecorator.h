#pragma once

#include <UiWidget/Text/RichTextWidgetDecorator.h>

namespace rocks::conversation_sample {

// 본문의 `<key name="E"/>`를 테두리 안의 키 이름으로 바꾼다(Docs/Design/UiToolkit/
// 53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.5절 6항 — 글자 사이 Widget 데코레이터 견본). name
// 속성이 없거나 비었으면 바꾸지 않고 InvalidArgument다(글자 위젯이 경고하고 태그를 그대로 둔다).
//
// 사용 예:
//   const ClassRef<ui::RichTextBlockDecorator> classes[] = {
//       ClassRef<ui::RichTextBlockDecorator>::Of<ConversationKeyDecorator>()};
//   (void)body.SetDecoratorClasses(classes);
ROCKS_CLASS()
class ROCKS_UICONVERSATIONSAMPLE_API ConversationKeyDecorator final
    : public ui::RichTextWidgetDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit ConversationKeyDecorator(Allocator& allocator) noexcept;

    bool Supports(const ui::RichTextTagView& tag) const noexcept override;
    Result<RootRef<ui::Widget>> CreateWidget(ObjectRegistry& objects, ObjectHandle owner,
                                             const ui::RichTextTagView& tag) noexcept override;
};

} // namespace rocks::conversation_sample
