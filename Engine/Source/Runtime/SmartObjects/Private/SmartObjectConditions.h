#pragma once

#include "SmartObjectRuntime.h"

#include <Core/Containers/Array.h>
#include <Object/InstancedStruct.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <WorldConditions/WorldConditionContext.h>
#include <WorldConditions/WorldConditionState.h>

namespace rocks {

// 사용자 값의 멤버가 채울 문맥 data다.
struct SmartObjectUserLink {
    // 사용자 값 스키마의 필드 번호다.
    usize field = 0;
    WorldConditionDataRef data;
};

// 사용자 형식과 문맥 layout의 짝짓기다(Docs/Design/SmartObject 4.10절): 이름이 대소문자를 빼고 같고
// 형식이 맞는 멤버와 data를 잇는다. 클래스 data에는 약한 객체 참조 멤버를, struct data에는 같은
// 형식의 멤버를 잇는다. Persistent data는 객체의 것이라 잇지 않는다. 오류: 할당 실패.
Result<void> LinkSmartObjectUser(const InstancedStruct<>& user,
                                 const WorldConditionContextLayout& layout,
                                 Array<SmartObjectUserLink>& out) noexcept;

// 객체 하나의 조건 식들을 평가하는 문맥이다. 부르는 동안 스택에 둔다. object의 정의에 조건이 있어야
// 한다(ConditionLayout이 있다).
class SmartObjectConditionContext {
public:
    SmartObjectConditionContext(SmartObjectSubsystem& objects, World& world,
                                const SmartObjectRuntime& object,
                                SmartObjectHandle handle) noexcept;
    SmartObjectConditionContext(const SmartObjectConditionContext&) = delete;
    SmartObjectConditionContext& operator=(const SmartObjectConditionContext&) = delete;

    // 사용자 값에서 이은 멤버를 넣는다. user는 이 문맥보다 오래 살아야 한다.
    void SetUser(const InstancedStruct<>& user, Span<const SmartObjectUserLink> links) noexcept;

    // 이제부터 slot의 식을 본다. 빈 값이면 객체 전체의 식이다.
    void SetSlot(SmartObjectSlotHandle slot) noexcept;

    // 식의 답이다. 활성이 아니면 활성화하고, 활성화하지 못하면 거짓이다(SMOD5). 조건이 없는 식은
    // 참이다.
    bool IsTrue(WorldConditionState& state) noexcept;
    void Activate(WorldConditionState& state) noexcept;
    void Deactivate(WorldConditionState& state) noexcept;

private:
    WorldConditionContext context_;
    // 문맥이 가리키는 값이다.
    SmartObjectHandle object_;
    SmartObjectSlotHandle slot_;
};

} // namespace rocks
