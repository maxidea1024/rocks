#pragma once

#include <GameplayInteractions/Ai/SmartObjectMoveTarget.h>
#include <SmartObjects/SmartObjectClaimHandle.h>
#include <SmartObjects/SmartObjectEntranceRequest.h>
#include <SmartObjects/SmartObjectEntranceSelection.h>

namespace rocks {

// AiTaskUseSmartObject의 설정이다(Docs/Design/SmartObject 6.3절).
struct UseSmartObjectSetup {
    UseSmartObjectSetup() noexcept {
        entrance.selection = SmartObjectEntranceSelection::NearestToSearchLocation;
        entrance.useSlotLocationAsFallback = true;
    }

    // 쓸 자리의 예약이다. task가 맡아서 끝날 때 푼다.
    SmartObjectClaimHandle claim;
    SmartObjectMoveTarget moveTo = SmartObjectMoveTarget::Entrance;
    // moveTo가 Entrance일 때의 요청이다. user와 searchLocation은 task가 Pawn으로 채우고,
    // locationType은 늘 Entry다.
    SmartObjectEntranceRequest entrance;
    // 쓰는 동안 AI의 판단(behavior tree 등)을 멈춘다.
    bool lockAiLogic = true;
};

} // namespace rocks
