#pragma once

#include <Core/Guid.h>
#include <UiWidget/Binding/WidgetFieldBindings.h>

namespace rocks::ui {

// 결합 한 방향의 실행이다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md 53.5.2절
// 7항). 실행 중에 같은 방향이 다시 들어오면 Warning 후 건너뛴다(UE View/MVVMView.cpp 816–828행 —
// 건너뛴 실행은 실패가 아니다). 즉시·지연·매 프레임 실행이 모두 이것을 거친다.
struct ViewModelBindingGuard {
    WidgetFieldBindings::Setter setter;
    Guid binding;
    bool running = false;

    // value를 written(쓸 객체 — 정방향은 대상 위젯, 역방향은 소스)에 쓴다. setter가 비었으면(목록
    // items 결합 — RunItems로만 실행한다) Warning 후 Unsupported다.
    Result<void> Run(ObjectRegistry& objects, ObjectHandle written,
                     const FieldValue& value) noexcept;
    // items를 목록 list(ListViewWidget 파생)의 SetListItems로 바꾼다(목록 items 객체 배열 결합 —
    // 53.7.4절 6항 c). 재진입 규칙은 Run과 같다. 오류는 ApplyItems와 같다.
    Result<void> RunItems(ObjectRegistry& objects, ObjectHandle list,
                          Span<const ObjectHandle> items) noexcept;
    // 재진입 막기 없이 items를 list에 반영한다(Construct의 첫 실행 — guard 전). 목록 항목이 이미
    // items와 같은 순서면 아무것도 하지 않는다(Tick 결합이 매 프레임 목록을 다시 쓰지 않게).
    // 오류: list가 목록이 아니면 Resolve의 오류, SetListItems의 오류(null·중복 원소
    // InvalidArgument).
    static Result<void> ApplyItems(ObjectRegistry& objects, ObjectHandle list,
                                   Span<const ObjectHandle> items) noexcept;
};

} // namespace rocks::ui
