#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRegistry.h>
#include <UiFramework/Text/RichText/RichTextDecorator.h>

namespace rocks::ui {

// 서식 텍스트가 에셋에서 클래스로 고르는 데코레이터다(UE URichTextBlockDecorator — Docs/Design/
// UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.3절).
// RichTextBlockWidget::SetDecoratorClasses에 클래스를 주면, 위젯이 Element를 만들 때 클래스마다
// 객체 하나를 만들고(outer는 그 위젯) CreateDecorator를 한 번 부른다. 설정 값은 파생 클래스로 준다.
// 태그를 Widget으로 바꾸려면 RichTextWidgetDecorator를 쓴다.
//
// owner는 RichTextBlockWidget handle이다(호출 중 그 위젯이 쓰기로 빌려져 있을 수 있어 참조 대신
// handle을 준다 — 읽기는 Resolve로 한다).
//
// 사용 예:
//   Result<SharedPtr<RichTextDecorator>> CreateDecorator(ObjectRegistry& objects,
//                                                        ObjectHandle) noexcept override {
//       auto made = SharedPtr<KeyIconDecorator>::TryMake(objects.ObjectAllocator());
//       ...
//   }
ROCKS_CLASS(Abstract)
class ROCKS_UIWIDGET_API RichTextBlockDecorator : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit RichTextBlockDecorator(Allocator& allocator) noexcept;

    // 글자에 쓸 데코레이터를 만든다. 실패하거나 null(InvalidArgument)이면 위젯의 TakeElement가 그
    // 오류로 실패한다.
    virtual Result<SharedPtr<RichTextDecorator>> CreateDecorator(ObjectRegistry& objects,
                                                                 ObjectHandle owner) noexcept = 0;
    // 위젯이 이 데코레이터를 놓는다(명시 ReleaseElements, 또는 다시 만들기 직전). 이 뒤로 이 객체는
    // 쓰이지 않는다. 기본은 아무 일도 하지 않는다.
    virtual void OnReleased(ObjectRegistry& objects) noexcept;
};

} // namespace rocks::ui
