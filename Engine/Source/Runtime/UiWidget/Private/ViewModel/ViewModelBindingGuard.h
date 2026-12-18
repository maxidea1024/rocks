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

    // value를 written(쓸 객체 — 정방향은 대상 위젯, 역방향은 소스)에 쓴다.
    Result<void> Run(ObjectRegistry& objects, ObjectHandle written,
                     const FieldValue& value) noexcept;
};

} // namespace rocks::ui
