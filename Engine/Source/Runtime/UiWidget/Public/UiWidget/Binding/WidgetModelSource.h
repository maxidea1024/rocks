#pragma once

#include <UiWidget/Binding/WidgetFieldBindings.h>

namespace rocks::ui {

// 화면의 모든 속성 바인딩이 읽을 모델이다(Docs/Design/UiToolkit 40.3절). 변경은 모델 객체의 Notify
// 필드 통지(변경 통지 CN1)로 온다 — 모델은 setter에서 NotifyChanged·SetAndNotify로 알리거나 경로
// 쓰기(PathWrite)를 쓴다.
struct WidgetModelSource {
    ObjectHandle object;
};

// 화면 수명 동안 구독을 유지한다(바인딩 묶음 하나 — 소멸하면 구독을 모두 지운다). 템플릿 생성은
// 게시 전(staged) 객체를 다루므로 Add·AddTwoWay는 연결을 쌓아 두고, 게시 뒤 Activate가
// 구독한다(통지 구독은 살아 있는 객체만 — CN-D5). 인스턴스 생성 도중 실패해도 설치한 구독은 이
// 객체와 함께 사라진다.
class ROCKS_UIWIDGET_API WidgetModelConnections {
public:
    WidgetModelConnections(Allocator& allocator, ObjectRegistry& objects) noexcept;
    // 원천 field가 바뀌면 setter로 target에 적용한다(field는 Notify여야 한다).
    Result<void> Add(ObjectHandle source, Guid field, ObjectHandle target,
                     WidgetFieldBindings::Setter setter) noexcept;
    // 양방향이다: 모델 field → target(forward), target의 targetField → 모델(reverse — 비우면 모델
    // 필드 경로 쓰기). 두 필드 모두 Notify여야 한다. 한쪽 적용이 다른 쪽 통지를 부르는 순환은
    // 막는다.
    Result<void> AddTwoWay(ObjectHandle model, Guid field, ObjectHandle target, Guid targetField,
                           WidgetFieldBindings::Setter forward,
                           WidgetFieldBindings::Setter reverse) noexcept;
    // 쌓아 둔 연결을 구독한다(게시 뒤 한 번 — 모두 걸거나 하나도 걸지 않는다). 구독 오류(원천
    // 필드가 Notify가 아니면 InvalidArgument 등)는 그대로다.
    Result<void> Activate() noexcept;

private:
    struct Pending {
        ObjectHandle source;
        Guid field;
        ObjectHandle target;
        WidgetFieldBindings::Setter setter;
    };

    Allocator& allocator_;
    WidgetFieldBindings bindings_;
    Array<Pending> pending_;
};

} // namespace rocks::ui
