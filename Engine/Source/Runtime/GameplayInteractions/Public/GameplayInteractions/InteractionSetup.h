#pragma once

#include <Object/ObjectHandle.h>
#include <SmartObjects/SmartObjectClaimHandle.h>
#include <SmartObjects/SmartObjectEntranceHandle.h>
#include <SmartObjects/SmartObjectOccupancy.h>

namespace rocks {

// 상호작용 하나를 시작하는 값이다(InteractionRunner::Activate — Docs/Design/SmartObject 6.2절).
struct InteractionSetup {
    // 자리를 쓰는 Actor다.
    ObjectHandle user;
    // 지금 유효한 예약이다.
    SmartObjectClaimHandle claim;
    // 들어온 입구다. 입구로 오지 않았으면 비운다.
    SmartObjectEntranceHandle entrance;
    // claim으로 OccupySlot(claim, TypeIdOf<StateTreeInteractionBehavior>())이 준 값이다.
    SmartObjectOccupancy occupancy;
};

} // namespace rocks
