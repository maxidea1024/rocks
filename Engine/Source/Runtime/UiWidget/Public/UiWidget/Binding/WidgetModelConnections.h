#pragma once

#include <UiWidget/Binding/WidgetFieldBindings.h>

namespace rocks::ui {

// ViewModel 결합의 구독 묶음이다(Docs/Design/UiToolkit 40.3절·53.5절 — 소멸하면 구독을 모두
// 지운다). Add·AddTwoWay는 연결을 쌓아 두고 Activate가 한꺼번에 구독한다(통지 구독은 살아 있는
// 객체만 — CN-D5). 첫 값은 적용하지 않는다 — WidgetViewModels가 결합을 실행한 뒤 구독만 건다.
class ROCKS_UIWIDGET_API WidgetModelConnections {
public:
    WidgetModelConnections(Allocator& allocator, ObjectRegistry& objects) noexcept;
    // 소스 field가 바뀌면 setter로 target에 적용한다(field는 Notify여야 한다).
    Result<void> Add(ObjectHandle source, Guid field, ObjectHandle target,
                     WidgetFieldBindings::Setter setter) noexcept;
    // 양방향이다: 모델 field → target(forward), target의 targetField → 모델(reverse — 비우면 모델
    // 필드 경로 쓰기). 두 필드 모두 Notify여야 한다. 한쪽 적용이 다른 쪽 통지를 부르는 순환은
    // 막는다.
    Result<void> AddTwoWay(ObjectHandle model, Guid field, ObjectHandle target, Guid targetField,
                           WidgetFieldBindings::Setter forward,
                           WidgetFieldBindings::Setter reverse) noexcept;
    // 한 방향 → 소스다(OneWayToSource — 53.5.2절 7항): target의 targetField가 바뀌면 writer로
    // source에 쓴다. targetField는 Notify여야 한다.
    Result<void> AddToSource(ObjectHandle target, Guid targetField, ObjectHandle source,
                             WidgetFieldBindings::Setter writer) noexcept;
    // 소스 field가 바뀌면 값을 읽지 않고 빈 값으로 setter를 부른다(WidgetFieldBindings::
    // SubscribeChange — FieldValue에 실을 수 없는 목록 items 배열·칸 넷짜리 struct 결합,
    // Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.4절 6항 c·53.7.5절 6항 c).
    // field는 Notify여야 한다. 다른 Add와
    // 같이 Activate 전까지 쌓아 두기만 하고(이 호출의 오류는 쌓을 저장소 할당 실패 OutOfMemory뿐),
    // 구독 오류는 Activate가 낸다. 구독은 이 묶음이 소멸할 때 풀린다.
    //
    // 사용 예:
    //   (void)connections.AddChange(model, itemsField, list, deferredNotifySetter);
    //   if (auto active = connections.Activate(); !active) { ... }
    Result<void> AddChange(ObjectHandle source, Guid field, ObjectHandle target,
                           WidgetFieldBindings::Setter setter) noexcept;
    // 모델 field 경로 쓰기 setter다(모델 소스의 TwoWay·OneWayToSource 역방향 — CN1b가 모델 필드
    // 통지를 낸다).
    static WidgetFieldBindings::Setter FieldWriter(Guid field) noexcept;
    // 쌓아 둔 연결을 구독한다(게시 뒤 한 번 — 모두 걸거나 하나도 걸지 않는다). 구독 오류(소스
    // 필드가 Notify가 아니면 InvalidArgument 등)는 그대로다.
    Result<void> Activate() noexcept;
    // 소스가 살아 있는 구독 수다(시험·진단 — WidgetFieldBindings::BindingCount).
    usize BindingCount() const noexcept;
    // 연결의 재진입 검사를 끈다(Activate 전 — WidgetFieldBindings::AllowReentrantSetters). setter가
    // 스스로 재귀를 막는 ViewModel 결합이 쓴다.
    void AllowReentrantSetters() noexcept;

private:
    struct Pending {
        ObjectHandle source;
        Guid field;
        ObjectHandle target;
        WidgetFieldBindings::Setter setter;
        // 참이면 값을 읽지 않는 구독이다(AddChange).
        bool change = false;
    };

    Allocator& allocator_;
    WidgetFieldBindings bindings_;
    Array<Pending> pending_;
};

} // namespace rocks::ui
