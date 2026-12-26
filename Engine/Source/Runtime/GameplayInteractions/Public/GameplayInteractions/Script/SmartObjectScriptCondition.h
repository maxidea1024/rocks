#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <SmartObjects/SmartObjectHandle.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <World/Actor.h>

namespace rocks {

// Sparks로 만드는 Smart Object 선택 조건의 기반이다(Docs/Design/SmartObject 7.2절). 정의 에셋의
// SmartObjectScriptConditionNode가 파생 클래스를 고른다. 객체는 등록된 Smart Object마다, 식에 든
// 노드마다 하나다. 그래서 필드의 값은 다음 평가까지 남는다. 저장·복제하지 않는다.
//
// 찾을 때마다 부르므로 자주 찾는 자리에는 C++ WorldCondition이 낫다. 여기서 자리를 예약하거나
// 태그를 바꿀 수 없다(찾는 동안이다).
//
// 사용 예(Sparks):
//   class IsOpenAtNight : SmartObjectScriptCondition {
//       var OpenHour: float = 20.0;
//
//       override fn ReceiveIsMet(user: Actor?, object: SmartObjectHandle,
//                                slot: SmartObjectSlotHandle): Result<bool> {
//           return World.System<ClockSystem>().Hour() >= OpenHour;
//       }
//   }
ROCKS_CLASS(ScriptType, ScriptExtensible, ScriptWorldAccess, Abstract)
class ROCKS_GAMEPLAYINTERACTIONS_API SmartObjectScriptCondition : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectScriptCondition(Allocator& allocator) noexcept;

    // user가 이 자리를 쓸 수 있는지다. user는 자리를 찾는 Actor이고, 모르면 비었다. 객체 전체의
    // 조건이면 slot은 빈 handle이다(SmartObjectSystem의 IsSlotValid가 거짓). 오류를 돌려주면
    // Warning을 남기고 거짓으로 본다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<bool> ReceiveIsMet(WeakObjectRef<Actor> user, const SmartObjectHandle& object,
                                      const SmartObjectSlotHandle& slot) noexcept;
};

} // namespace rocks
