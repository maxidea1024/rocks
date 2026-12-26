#pragma once

#include <AbilityCues/CueRuntimeElement.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeSystem.h>

namespace rocks::detail {

// EffectCueElement의 실행 객체다.
class EffectCueRuntime final : public CueRuntimeElement {
public:
    EffectCueRuntime(SoftObjectRef<PlumeSystem> system, String magnitudeVariable) noexcept
        : system_(Move(system)), magnitudeVariable_(Move(magnitudeVariable)) {
    }

    // 이펙트를 그리지 않는 World면 아무것도 하지 않고 성공이다. 오류: 시스템을 읽지 못했으면
    // NotFound, 만들거나 붙이지 못함.
    Result<void> Play(CuePlayContext& context) const noexcept override;

private:
    SoftObjectRef<PlumeSystem> system_;
    String magnitudeVariable_;
};

} // namespace rocks::detail
