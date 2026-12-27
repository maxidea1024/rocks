#pragma once

#include <Core/Math/Transform.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class SmartObjectSubsystem;
class World;

// 시험(SmartObjectTest)이 도는 자리다(Docs/Design/SmartObject 8.7절). 부르는 동안만 쓴다.
struct SmartObjectTestContext {
    World& world;
    // 도는 중이다. 그릴 때는 멈췄을 수 있다.
    SmartObjectSubsystem& objects;
    // 시험용 Actor와 그 대표 컴포넌트의 위치다.
    ObjectHandle actor;
    Transform transform;
};

} // namespace rocks
