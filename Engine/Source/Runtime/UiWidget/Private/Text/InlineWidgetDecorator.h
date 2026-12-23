#pragma once

#include "InlineWidgetHost.h"

#include <Core/Containers/Array.h>
#include <UiFramework/Text/RichText/RichTextDecorator.h>

namespace rocks::ui {

// RichTextWidgetDecorator 객체를 RichText가 쓰는 데코레이터로 잇는다(Docs/Design/UiToolkit/
// 53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.3절). RichText와 툴팁 사본이 나눠 쥐므로 객체는
// handle로만 가리킨다.
class InlineWidgetDecorator final : public RichTextDecorator {
public:
    // decorator는 RichTextWidgetDecorator, owner는 RichTextBlockWidget handle이다. objects는 이
    // 데코레이터보다 오래 살아야 한다.
    InlineWidgetDecorator(Allocator& allocator, ObjectRegistry& objects, ObjectHandle decorator,
                          ObjectHandle owner) noexcept;

    // 놓은 뒤에는 거짓이다(남은 Element가 다시 만들어도 새 Widget을 만들지 않는다).
    bool Supports(const RichTextTagView& tag) const noexcept override;
    Result<RichTextDecoration> Decorate(Allocator& allocator, const RichTextTagView& tag,
                                        const FontStyle& font) noexcept override;
    // 살아 있는 인라인 Widget을 모두 지금 해체하고 문을 닫는다.
    void Close() noexcept;

private:
    ObjectRegistry& objects_;
    ObjectHandle decorator_;
    ObjectHandle owner_;
    Array<WeakPtr<InlineWidgetHost>> hosts_;
    // 앱에 붙기 전에 버려진 인라인 Widget이다(첫 Decorate가 만든다).
    SharedPtr<InlineWidgetRemains> remains_;
    bool closed_ = false;
};

} // namespace rocks::ui
