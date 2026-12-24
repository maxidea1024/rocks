#pragma once

#include <Object/ObjectRefs.h>
#include <UiWidget/Core/Widget.h>
#include <UiWidget/Text/RichTextBlockDecorator.h>

namespace rocks::ui {

class InlineWidgetDecorator;

// 태그를 글자 사이 Widget으로 바꾸는 데코레이터다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.09-Uh4Design.ko.md 53.9.3절 3–6항). 파생 클래스는 Supports와 CreateWidget만 구현한다. 태그의
// alt 속성은 그 자리의 접근 글자다.
//
// 수명: 마크업을 다시 만들 때마다(글자·스타일·색 변경 포함) CreateWidget을 다시 부르고 앞 Widget은
// 놓는다. 다시 만들기가 실패하면 앞 Widget이 그대로 남는다. 놓은 Widget의
// ReleaseElements(UserWidget OnDestruct 포함)는 앱의 다음 프레임에 부르고, 글자 위젯을 명시
// 해제하면 바로 부른다. 말줄임 전체 글자 툴팁도 같은 데코레이터를 부르므로 한 태그에 Widget이 둘일
// 수 있다.
//
// 사용 예(<key action="Jump"/>을 키 그림 Widget으로):
//   ROCKS_CLASS()
//   class KeyDecorator final : public RichTextWidgetDecorator {
//       bool Supports(const RichTextTagView& tag) const noexcept override {
//           return tag.Name() == "key";
//       }
//       Result<RootRef<Widget>> CreateWidget(ObjectRegistry& objects, ObjectHandle owner,
//                                            const RichTextTagView& tag) noexcept override {
//           auto made = ConstructInlineWidget(objects, owner, GeneratedType<KeyWidget>::Id());
//           ...  // tag.Attribute("action")으로 채운다
//           return made;
//       }
//   };
ROCKS_CLASS(Abstract)
class ROCKS_UIWIDGET_API RichTextWidgetDecorator : public RichTextBlockDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit RichTextWidgetDecorator(Allocator& allocator) noexcept;

    // 이 태그를 바꿀지다.
    virtual bool Supports(const RichTextTagView& tag) const noexcept = 0;
    // 태그 자리에 놓을 새 Widget이다. 부를 때마다 새로 만든다(이미 화면에 있는 Widget은
    // AlreadyExists다). 실패하면 경고 로그를 남기고 그 태그를 알 수 없는 태그처럼 둔다.
    virtual Result<RootRef<Widget>> CreateWidget(ObjectRegistry& objects, ObjectHandle owner,
                                                 const RichTextTagView& tag) noexcept = 0;

    Result<SharedPtr<RichTextDecorator>> CreateDecorator(ObjectRegistry& objects,
                                                         ObjectHandle owner) noexcept final;
    void OnReleased(ObjectRegistry& objects) noexcept final;

protected:
    // owner가 속한 WidgetTree 아래에 type Widget을 만든다. 글꼴 서비스·클립보드를 그 트리에서 찾기
    // 때문에 인라인 Widget은 이 함수로 만든다. 오류: owner가 WidgetTree에 속하지 않음 TypeMismatch,
    // 그 밖은 WidgetTree::ConstructWidget과 같다.
    Result<RootRef<Widget>> ConstructInlineWidget(ObjectRegistry& objects, ObjectHandle owner,
                                                  TypeId type) noexcept;

private:
    ROCKS_NATIVE() SharedPtr<InlineWidgetDecorator> decorator_;
    // 다음 인라인 Widget 이름의 번호다. 앞 Widget은 GC 전까지 이름을 쥐므로 늘 새 번호를 쓴다.
    ROCKS_NATIVE() uint64 nextWidget_ = 0;
};

} // namespace rocks::ui
