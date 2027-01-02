#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과 채널의 마지막 쓰기 단계다(UE UNiagaraDataChannel::FinalWriteTickGroup —
// Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md 12.14.4절). 값은 World
// TickPhase와 같다(Plume 모듈은 World에 의존하지 않는다 — EnginePlume이 static_assert로 맞춘다).
// UE TG_StartPhysics·TG_DuringPhysics·TG_EndPhysics는 Physics다(PUD523).
//
// 사용 예:
//   channel.finalWritePhase = PlumeChannelWritePhase::PostPhysics;
ROCKS_ENUM()
enum class PlumeChannelWritePhase : uint8 {
    PrePhysics = 0,
    Physics = 1,
    PostPhysics = 2,
    LateUpdate = 3,
    PreRender = 4,
};

} // namespace rocks
