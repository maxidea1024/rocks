#pragma once

#include "ShakeReach.h"

#include <AbilityCues/CueRuntimeElement.h>
#include <AbilityCues/CueStrength.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Gameplay/Camera/Shakes/CameraShakeDefinition.h>
#include <Gameplay/Camera/Shakes/CameraShakePlaySpace.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// CameraShakeCueElement의 실행 객체다.
class CameraShakeCueRuntime final : public CueRuntimeElement {
public:
    // reach가 있으면 모든 플레이어를, 없으면 대상을 조종하는 플레이어만 흔든다.
    CameraShakeCueRuntime(CameraShakeDefinition&& shake, const CueStrength& strength,
                          CameraShakePlaySpace playSpace,
                          const Optional<ShakeReach>& reach) noexcept
        : shake_(Move(shake)), strength_(strength), playSpace_(playSpace), reach_(reach) {
    }

    // 흔들 플레이어가 없으면 아무것도 하지 않고 성공이다. 여럿 가운데 실패한 것이 있으면 나머지를
    // 흔든 뒤 처음 오류를 돌려준다.
    Result<void> Play(CuePlayContext& context) const noexcept override;

    // 거리로 줄일 때만 자리를 쓴다.
    bool NeedsPlace() const noexcept override {
        return reach_.HasValue();
    }

private:
    // player는 PlayerController다. null이면 아무것도 하지 않는다.
    Result<void> Shake(CuePlayContext& context, ObjectHandle player, double scale) const noexcept;

    // 이 객체의 주소가 흔들림의 종류다. 켠 흔들림은 종류를 견줄 때 주소만 보고 값은 읽지 않는다.
    CameraShakeDefinition shake_;
    CueStrength strength_;
    CameraShakePlaySpace playSpace_;
    Optional<ShakeReach> reach_;
};

} // namespace rocks::detail
