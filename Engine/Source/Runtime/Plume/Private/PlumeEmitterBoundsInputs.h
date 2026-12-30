#pragma once

#include <Core/Math/Transform.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeBounds.h>

namespace rocks {

// 이미터 경계 계산(UE PostTick)에 시스템 인스턴스가 주는 값이다(Docs/Design/Plume/08-Simulation/
// 08.19-Pu5eSpaceAndBounds.ko.md 8.19.4절). 공개 API가 아니다.
// - emitterFixed: 실행 중 이미터 고정 경계(SetEmitterFixedBounds — 무효면 없음, 우선순위 1).
// - systemFixed: 시스템 고정 경계 override(설정 fixedBounds — 무효면 없음, 우선순위 2).
// - relativeTransform: 소유자의 tile 기준 상대 변환(Mesh 계산기 offset).
// - systemName: Programmable 경고 문구의 시스템 이름.
//
// 수명: 포인터는 이미터 Tick 동안 유효해야 한다(인스턴스·묶음 소유).
struct PlumeEmitterBoundsInputs {
    const PlumeBounds* emitterFixed = nullptr;
    const PlumeBounds* systemFixed = nullptr;
    const Transform* relativeTransform = nullptr;
    StringView systemName;
};

} // namespace rocks
