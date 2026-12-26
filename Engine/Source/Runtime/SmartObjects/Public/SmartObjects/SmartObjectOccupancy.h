#pragma once

#include <Core/Memory/SharedPtr.h>
#include <SmartObjects/SmartObjectTemplate.h>

namespace rocks {

// 점유한 자리에서 할 일이다(Docs/Design/SmartObject 4.5절). 정의의 실행 사본을 같이 쥐므로 객체가
// 없어진 뒤에도 behavior를 읽을 수 있다.
struct SmartObjectOccupancy {
    SharedPtr<const SmartObjectTemplate> definition;
    // OccupySlot에 준 클래스의 행동이다. 그 클래스의 실행 형식으로 바꿔 쓴다.
    const SmartObjectRuntimeBehavior* behavior = nullptr;
};

} // namespace rocks
