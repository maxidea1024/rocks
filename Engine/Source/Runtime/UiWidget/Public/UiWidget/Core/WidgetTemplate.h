#pragma once

#include <Object/ClassRef.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/Animation/WidgetAnimationEventBinding.h>
#include <UiWidget/Binding/WidgetEventBinding.h>
#include <UiWidget/Extensions/WidgetTemplateExtension.h>

namespace rocks::ui {

class WidgetEventCatalog;

// 컴파일된 위젯 트리와 바인딩을 이용해 독립적인 화면 인스턴스를 생성한다.
class ROCKS_UIWIDGET_API WidgetTemplate {
public:
    explicit WidgetTemplate(Allocator& allocator) noexcept;

    // 에셋 저장소와 다른 게임 저장소에도 생성할 수 있다. 객체 그래프·결합·확장 객체를 한 번에
    // 공개한다. ViewModel 소스는 인스턴스를 만든 뒤 UserWidget::SetViewModel로 준다(53.5.1절 3항 —
    // 결합은 Construct 때 실행한다).
    Result<RootRef<UserWidget>>
    Instantiate(ObjectRegistry& objects, ObjectHandle outer = {}, StringView name = {},
                const WidgetEventCatalog* events = nullptr) const noexcept;

private:
    friend class WidgetAsset;
    struct Binding {
        TypeId declaringType;
        Guid field;
        usize nodeIndex;
        bool animation;
    };

    struct EventConnection {
        Array<WidgetEventBinding> bindings;
        TypeId senderType;
        usize nodeIndex;
    };

    ClassRef<UserWidget> controller_;
    Array<Array<uint8>> animations_;
    Array<uint8> graph_;
    Array<Binding> bindings_;
    Array<EventConnection> events_;
    // 인스턴스 Commit 뒤 UserWidget 사건 결합으로 등록할 애니메이션 사건 결합이다(53.6.3절 3항).
    Array<WidgetAnimationEventBinding> animationEvents_;
    // 에셋 확장 자료를 Compile한 값이다(53.5.1절 1항 — 인스턴스마다 확장 객체를 만든다).
    Array<SharedPtr<const WidgetTemplateExtension>> extensions_;
};

} // namespace rocks::ui
