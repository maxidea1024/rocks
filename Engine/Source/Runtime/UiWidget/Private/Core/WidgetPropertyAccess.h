#pragma once

#include <Object/ConstructionContext.h>
#include <UiWidget/Binding/WidgetFieldBindings.h>
#include <UiWidget/ViewModel/ViewModelBindingMode.h>

namespace rocks::ui {

// 생성 트랜잭션 안에서는 staged 접근자를, 게시 후 변경 통지에서는 live 접근자를 쓴다.
struct WidgetPropertyAccess {
    Result<void> (*apply)(ConstructionContext&, ObjectHandle, const FieldValue&,
                          Allocator&) noexcept;
    WidgetFieldBindings::Setter (*live)() noexcept;
};

// 결합 하나를 검사한다(Docs/Design/UiToolkit 40.6절·53.5절): 두 필드가 있음(NotFound), 형식
// 일치(TypeMismatch), 소스 읽기·대상 setter(Unsupported), OneTime이 아니면 소스 필드가
// Notify(InvalidArgument), TwoWay면 대상 필드도 Notify(InvalidArgument)이고 소스를 쓸 수 있음(위젯
// 소스는 setter, 그 밖은 ReadOnly가 아닌 쓰기 — 아니면 Unsupported). 성공하면 대상 접근자다.
// OneWayToSource는 대상 필드 읽기(Unsupported)·Notify(InvalidArgument)와 소스 쓰기(Unsupported)만
// 보고 빈 접근자를 돌려준다(53.5.2절 7항 — 대상 setter를 쓰지 않는다).
Result<WidgetPropertyAccess> ValidateWidgetPropertyBinding(const TypeLease& source,
                                                           const TypeLease& target,
                                                           Guid sourceField, Guid targetField,
                                                           ViewModelBindingMode mode) noexcept;
Result<WidgetPropertyAccess> ResolveWidgetProperty(const TypeLease& widget, Guid field) noexcept;

} // namespace rocks::ui
