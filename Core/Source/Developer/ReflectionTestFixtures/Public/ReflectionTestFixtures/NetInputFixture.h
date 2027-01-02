#pragma once

#include <Base/Compiler.h>
#include <Core/Guid.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <ReflectionTestFixtures/ReplicatedFixture.h>

// 클라이언트가 tick마다 보내는 입력의 시험 대상이다(Docs/Design/GameNetworking 9.19절): 누르고 있는
// 값과 눌린 순간, 기본값이 0이 아닌 눌림, 상속, 상한보다 큰 입력을 둔다.
namespace rocks::reflection_fixture {

// 눌린 순간에 딸린 값이다. 번호가 기본값이면 누르지 않은 것이다.
ROCKS_STRUCT()
struct InputPress {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(NetRange = "-1..100") int32 number = -1;
    ROCKS_PROPERTY(NetPrecision = 0.01) Vec3 aim;
};

ROCKS_STRUCT(NetInput)
struct InputMove {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(NetRange = "-1..1", NetPrecision = 0.01) float forward = 0.0f;
    ROCKS_PROPERTY(NetEdge) bool jump = false;
    ROCKS_PROPERTY() bool sprint = false;
    ROCKS_PROPERTY() Rotator<float> look;
    ROCKS_PROPERTY() ReplicatedStance stance = ReplicatedStance::Stand;
    ROCKS_PROPERTY() float throttle = 0.25f;
};

ROCKS_STRUCT()
struct InputFire : public InputMove {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(NetEdge) InputPress fire;
    ROCKS_PROPERTY() WeakObjectRef<ReplicatedModel> target;
};

// 1,023 bit를 넘는다.
ROCKS_STRUCT(NetInput)
struct InputTooLarge {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Guid first;
    ROCKS_PROPERTY() Guid second;
    ROCKS_PROPERTY() Guid third;
    ROCKS_PROPERTY() Guid fourth;
    ROCKS_PROPERTY() Guid fifth;
    ROCKS_PROPERTY() Guid sixth;
    ROCKS_PROPERTY() Guid seventh;
    ROCKS_PROPERTY() Guid eighth;
};

} // namespace rocks::reflection_fixture
