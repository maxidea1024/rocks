#pragma once

#include <Core/Delegate.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectRegistry.h>
#include <UiWidget/Animation/WidgetAnimationEventKey.h>

namespace rocks::ui {

// 키 시각 규칙이다(53.6.3절 5항): 유한하고 0 이상 duration 이하이며 시간 오름차순이고 함수 id가
// 있다. 어기면 InvalidArgument다.
Result<void> ValidateWidgetAnimationEventKeys(Span<const WidgetAnimationEventKey> keys,
                                              float duration) noexcept;

// 애니메이션 이벤트 키·사건 결합이 부를 수 있는 함수를 찾는다(Docs/Design/UiToolkit/
// 53-Ut6Completion/53.06-Uh2Design.ko.md 53.6.3절 5항): controller 형식 owner와 그 기반 체인의
// 함수 function이고, 멤버(Static 아님)이며 EditorOnly가 아니고 매개변수·반환 값이 없다
// (Result<void>는 허용). 오류: 없음 NotFound, 규칙 위반 InvalidArgument.
Result<FunctionHandle> FindWidgetAnimationEventFunction(TypeRegistry& types, TypeId owner,
                                                        Guid function) noexcept;

// widget(UserWidget)의 실제 형식에서 function을 찾아 부른다. 오류: 찾기 오류(위와 같다), 호출
// 오류, 함수 자신의 Result 실패 코드다. 부르는 쪽이 Warning으로 남긴다(재생은 계속).
Result<void> CallWidgetAnimationEventFunction(ObjectRegistry& objects, ObjectHandle widget,
                                              Guid function) noexcept;

// widget의 function을 부르는 사건 결합 delegate다(에셋 사건 결합 — 53.6.3절 3항). 호출 실패는
// Warning이다. objects는 delegate보다 오래 산다(결합은 widget의 재생 목록이 쥔다).
Delegate<void()> MakeWidgetAnimationEventCallback(ObjectRegistry& objects, ObjectHandle widget,
                                                  Guid function) noexcept;

} // namespace rocks::ui
