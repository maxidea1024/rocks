#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Object/ClassRef.h>
#include <Object/ObjectHandle.h>
#include <SmartObjects/SmartObjectEntranceSelection.h>
#include <SmartObjects/SmartObjectLocationType.h>
#include <SmartObjects/SmartObjectSlotValidationFilter.h>
#include <SmartObjects/SmartObjectUserCapsule.h>
#include <World/Navigation/NavAgentProperties.h>

namespace rocks {

// 자리의 입구를 찾는 요청이다(UE FSmartObjectSlotEntranceLocationRequest — Docs/Design/SmartObject
// 5.3절). 기본값은 들어갈 입구를 모든 확인을 켜고 찾는다.
//
// 사용 예:
//   SmartObjectEntranceRequest request;
//   request.user = npc;
//   request.selection = SmartObjectEntranceSelection::NearestToSearchLocation;
//   request.searchLocation = npcLocation;
//   auto entrance = objects->FindEntrance(slot, request);
struct SmartObjectEntranceRequest {
    // 쓰려는 Actor다. filter와 nav agent를 여기서 얻고, trace와 겹침에서 뺀다. 비어도 된다.
    ObjectHandle user;
    // trace와 겹침에서 더 뺄 Actor다.
    ObjectHandle ignoredActor;
    // 비면 user의 SmartObjectUserComponent, 그것도 없으면 SmartObjectSlotValidationFilter다.
    ClassRef<SmartObjectSlotValidationFilter> validationFilter;
    // navmesh를 고를 값이다. 비면 user의 것, 그것도 없으면 NavAgentProperties의 기본값이다.
    Optional<NavAgentProperties> navAgent;
    // filter가 useNavigationCapsuleSize면 nav agent의 크기 대신 쓴다.
    Optional<SmartObjectUserCapsule> userCapsule;
    // selection이 NearestToSearchLocation일 때 거리를 재는 곳이다.
    Vec3d searchLocation;
    SmartObjectLocationType locationType = SmartObjectLocationType::Entry;
    SmartObjectEntranceSelection selection = SmartObjectEntranceSelection::First;
    // 입구를 navmesh로 옮긴다. navmesh가 탐색 범위 안에 없으면 쓸 수 없는 입구다.
    bool projectNavigation = true;
    // 입구를 바닥에 맞춘다(입구의 traceGroundLocation이 켜졌을 때).
    bool traceGround = true;
    // 입구에서 자리까지 가는 길을 확인한다(입구의 checkTransitionTrajectory가 켜졌을 때).
    bool checkTransition = true;
    // 입구에 사용자가 설 수 있는지 확인한다.
    bool checkEntranceOverlap = true;
    // 자리에 사용자가 들어갈 수 있는지 확인한다(자리에 SmartObjectSlotUserCollision이 있을 때).
    bool checkSlotOverlap = true;
    // 맞는 입구가 정의에 없으면 자리의 위치를 입구로 본다.
    bool useSlotLocationAsFallback = false;
    // 기울어진 객체에서도 입구의 사용자를 세운다. 방향의 yaw만 남긴다. 자리의 사용자
    // 충돌(SmartObjectSlotUserCollision)은 자리의 방향 그대로다.
    bool keepUpright = false;
};

} // namespace rocks
