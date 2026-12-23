#pragma once

#include "ViewModelViewData.h"
#include <UiWidget/Core/WidgetCompileDiagnostic.h>

namespace rocks {

class ObjectRegistry;
class TypeLease;

} // namespace rocks

namespace rocks::ui {

// 칸 넷짜리 struct 결합이다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.5절
// 6항 c — UE MVVM의 색·여백 속성 결합). FieldValue는 struct를 싣지 않으므로 통지는 값 없이 받고,
// 실행할 때 소스에서 칸 넷을 읽어 대상 setter를 한 번 부른다.

// 두 필드가 같은 struct 형식이고 그 형식이 LinearColor나 Vec4인지다(필드가 없으면 거짓 — 스칼라
// 결합 검사가 원인을 정한다).
bool IsViewModelVectorBinding(const TypeLease& source, Guid sourceField, const TypeLease& target,
                              Guid targetField) noexcept;

// binding을 검사해 out을 채운다(IsViewModelVectorBinding이 참일 때 부른다). 실패하면 code에 원인
// 진단 코드를 적는다. 오류: 방향이 OneWay·OneTime이 아니면 InvalidArgument
// (ViewModelBindingModeInvalid), OneWay인데 소스가 Notify가 아니면 InvalidArgument
// (ViewModelNotifyMissing), 대상이 애니메이션 속성 표에 없으면 Unsupported(BindingInvalid).
Result<void> ResolveViewModelVectorBinding(const TypeLease& source, const TypeLease& target,
                                           const ViewModelBinding& binding,
                                           CompiledViewModelVector& out,
                                           WidgetCompileDiagnosticCode& code) noexcept;

// end의 struct 필드 field를 읽어 target에 쓴다. 오류: 경로 읽기·setter의 오류 그대로.
Result<void> ApplyViewModelVector(ObjectRegistry& objects, ObjectHandle end, Guid field,
                                  const CompiledViewModelVector& vector,
                                  ObjectHandle target) noexcept;

} // namespace rocks::ui
