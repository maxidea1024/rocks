#pragma once

#include <Core/Math/Vector3.h>
#include <Gameplay/Ai/GenericTeamId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 접촉 사건이다(UE FAITouchEvent — Docs/Design/AiRuntime 9.13절). teamId는 otherActor의 team이다
// (AiSenseTouch::ReportTouchEvent가 채운다).
struct AiTouchEvent {
    Vec3d location = Vec3d();
    // 닿은 쪽(perception을 가진 쪽)이다.
    ObjectHandle touchReceiver;
    // 닿게 한 쪽(자극의 원천)이다.
    ObjectHandle otherActor;
    GenericTeamId teamId;
};

} // namespace rocks
