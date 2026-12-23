#pragma once

#include "ViewModelDeferredBindings.h"
#include <Core/Memory/SharedPtr.h>
#include <UiWidget/Binding/WidgetFieldBindings.h>
#include <UiWidget/ViewModel/ViewModelBinding.h>
#include <UiWidget/ViewModel/ViewModelExecution.h>

namespace rocks::ui {

// 긴 소스 경로 결합 하나의 감시자다(53.5.3절 6항 — UE 동적 소스, View/MVVMView.cpp 719행
// EvaluateSource·743행 HandledLibraryBindingValueChanged). 소스에서 끝 객체까지의 객체 사슬과 단계
// 구독·끝 필드 구독·역방향 구독을 쥔다. 단계 k의 통지가 오면 그 단계부터 다시 읽어 더 깊은 단계
// 구독과 끝 구독을 새 객체로 옮기고, 결합을 실행 시점 규칙대로 실행한다(Immediate는 바로, Delayed는
// 대기열). 구독 delegate는 감시자를 약하게 잡는다 — WidgetViewModels가 감시자를 버리면 아무것도
// 하지 않는다. 소유 스레드 전용이다.
class ViewModelSourcePathWatch {
public:
    // 감시할 결합이다. path는 Start가 복사한다. forward·reverse는 그 방향이 없으면 null이다.
    struct Setup {
        Guid binding;
        ObjectHandle root;
        Span<const Guid> path;
        Guid sourceField;
        ObjectHandle target;
        Guid targetField;
        ViewModelExecution execution = ViewModelExecution::Immediate;
        // 정방향 대기 키다(결합 번호 * 2 — 역방향은 + 1).
        usize key = 0;
        // 정의가 선택이면 빈 끝 객체를 알리지 않는다.
        bool optional = false;
        // 참이면 끝 구독과 실행이 값을 읽지 않는다(SubscribeChange — FieldValue에 실을 수 없는
        // 목록 items 배열 결합과 칸 넷짜리 struct 결합, 53.7.4절 6항 c·53.7.5절 6항 c). 실행하는
        // 쪽이 소스를 읽는다.
        bool valueless = false;
        SharedPtr<ViewModelBindingGuard> forward;
        SharedPtr<ViewModelBindingGuard> reverse;
        SharedPtr<ViewModelDeferredBindings> deferred;
        // 정의 경로 감시면(PropertyPath 생성 방식 — 53.5.3절 6항) 그 정의 번호와 WidgetViewModels
        // handle이다. 단계 통지가 오면 결합 대신 WidgetViewModels가 소스를 다시 정한다. Notify가
        // 아닌 단계는 구독하지 않는다(정의 경로에는 방향이 없다).
        usize definition = IndexNone;
        ObjectHandle owner{};
    };

    explicit ViewModelSourcePathWatch(ObjectRegistry& objects) noexcept;
    ViewModelSourcePathWatch(const ViewModelSourcePathWatch&) = delete;
    ViewModelSourcePathWatch& operator=(const ViewModelSourcePathWatch&) = delete;

    // 사슬을 읽고 구독을 건다(첫 실행은 하지 않는다 — WidgetViewModels가 한다). 구독 오류는
    // 그대로다(경로 길이가 상한을 넘으면 InvalidArgument).
    static Result<void> Start(const SharedPtr<ViewModelSourcePathWatch>& self,
                              const Setup& setup) noexcept;
    // 지금 끝 객체다(사슬 중간이 빈 참조면 null).
    ObjectHandle Leaf() const noexcept;
    // 살아 있는 구독 수다(시험·진단).
    usize SubscriptionCount() const noexcept;
    // root에서 path를 차례로 읽은 끝 객체다(구독 없이 — 읽기 실패·빈 참조면 null).
    static ObjectHandle Walk(ObjectRegistry& objects, ObjectHandle root,
                             Span<const Guid> path) noexcept;

private:
    // 단계 hop의 값이 바뀌었을 수 있다: hop보다 깊은 단계 구독과 끝 구독을 풀고, hop부터 다시
    // 읽어 새 객체에 건다.
    void Evaluate(usize hop) noexcept;
    // 단계 hop 통지를 받아 경로를 옮기고 결합을 실행한다.
    void OnHopChanged(usize hop) noexcept;
    // 역방향 통지 값을 지금 끝 객체에 쓴다.
    Result<void> WriteReverse(ObjectRegistry& objects, const FieldValue& value) noexcept;
    // 끝 객체가 비었음을 결합마다 한 번 알린다(선택 정의면 알리지 않는다 — 표시는 지연 상태의
    // 결합별 표시다).
    void WarnEmpty() noexcept;
    // 정의 경로 감시인지다.
    bool WatchesDefinition() const noexcept;
    // 단계 hop의 구독 delegate다(감시자를 약하게 잡는다).
    WidgetFieldBindings::Setter HopSetter(usize hop) const noexcept;

    ObjectRegistry& objects_;
    WidgetFieldBindings bindings_;
    WeakPtr<ViewModelSourcePathWatch> self_;
    Setup setup_;
    Guid path_[MaxViewModelSourcePath] = {};
    usize length_ = 0;
    // chain_[0]은 소스, chain_[k + 1]은 단계 k를 읽은 객체다.
    ObjectHandle chain_[MaxViewModelSourcePath + 1] = {};
    FieldNotifyHandle hops_[MaxViewModelSourcePath] = {};
    FieldNotifyHandle leaf_{};
    FieldNotifyHandle reverse_{};
};

} // namespace rocks::ui
