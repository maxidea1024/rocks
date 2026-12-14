#pragma once

#include <Ai/Perception/AiSenseMask.h>
#include <Core/Math/Vector3.h>
#include <Gameplay/Ai/GenericTeamId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;
struct AiStimulus;

// perception listener 번호다(UE FPerceptionListenerID — 시스템마다 1부터, 0은 없음).
using AiPerceptionListenerId = uint32;
inline constexpr AiPerceptionListenerId InvalidAiPerceptionListenerId = 0;

// perception 시스템이 쥔 listener 기록이다(UE FPerceptionListener — Docs/Design/AiRuntime 9.8절).
// 감각 공통 값만 둔다(감각별 값은 감각이 listener 번호로 따로 둔다). 위치·방향은 감각 갱신 전에
// 시스템이 담는다.
//
// 스레드: World의 게임 스레드 전용이다.
struct ROCKS_AI_API AiPerceptionListener {
    // 소속 component의 owner다(Controller면 그 Pawn, 아니면 owner — UE GetBodyActor). component가
    // 죽었으면 null이다.
    ObjectHandle BodyActor(World& world) const noexcept;

    // team 판정에 쓸 Actor다(UE GetTeamAgent): owner가 IGenericTeamAgent면 owner, 아니면 body.
    // 판정은 GenericTeamId::Attitude(world, 이 handle, target)가 한다(agent가 아니면 Neutral).
    ObjectHandle TeamAgent(World& world) const noexcept;

    bool HasSense(AiSenseId sense) const noexcept {
        return filter.ShouldRespondTo(sense);
    }

    // component에 자극을 넘기고 처리 표지를 둔다(UE RegisterStimulus). component가 죽었으면
    // 아무것도 하지 않는다.
    void RegisterStimulus(World& world, ObjectHandle source, const AiStimulus& stimulus) noexcept;

    // perception component다.
    ObjectHandle component;
    // component의 owner Actor다.
    ObjectHandle owner;
    // 받는 감각이다(UE Filter).
    AiSenseMask filter;
    // 눈 위치·방향이다(UE CachedLocation·CachedDirection).
    Vec3d cachedLocation = Vec3d();
    Vec3d cachedDirection = Vec3d(0.0, 0.0, 1.0);
    // team이다(UE TeamIdentifier).
    GenericTeamId teamId;
    // 처리할 새 자극이 있다(UE bHasStimulusToProcess).
    bool hasStimulusToProcess = false;
    AiPerceptionListenerId id = InvalidAiPerceptionListenerId;
};

} // namespace rocks
