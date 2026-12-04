#pragma once

#include <Object/ConstructionContext.h>
#include <UiWidget/Binding/WidgetFieldBindings.h>
#include <UiWidget/Binding/WidgetPropertyBinding.h>

namespace rocks::ui {

// 생성 트랜잭션 안에서는 staged 접근자를, 게시 후 변경 통지에서는 live 접근자를 쓴다.
struct WidgetPropertyAccess {
    Result<void> (*apply)(ConstructionContext&, ObjectHandle, const FieldValue&,
                          Allocator&) noexcept;
    WidgetFieldBindings::Setter (*live)() noexcept;
};

// 바인딩을 검사한다(Docs/Design/UiToolkit 40.6절): 형식 일치, 대상 setter, once가 아니면 원천
// 필드가 Notify(변경을 받을 수 있어야 한다 — 아니면 InvalidArgument), 양방향이면 대상 필드도
// Notify다.
Result<WidgetPropertyAccess>
ValidateWidgetPropertyBinding(const TypeLease& source, const TypeLease& target,
                              const WidgetPropertyBinding& binding) noexcept;

Result<WidgetPropertyAccess> ResolveWidgetProperty(const TypeLease& widget, Guid field) noexcept;

} // namespace rocks::ui
