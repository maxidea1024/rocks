#pragma once

#include <Base/Types.h>
#include <Gameplay/Ai/GenericTeamId.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 감각이 어느 소속(적·중립·아군)을 감지하는지다(UE FAISenseAffiliationFilter —
// Docs/Design/AiRuntime 9.8절). flag bit 번호는 TeamAttitude 값이다.
//
// 사용 예:
//   const uint8 flags = config.detectionByAffiliation.Flags();
//   if (AiSenseAffiliationFilter::ShouldSenseTeam(listenerTeam, eventTeam, flags)) { ... }
ROCKS_STRUCT()
struct ROCKS_AI_API AiSenseAffiliationFilter {
    ROCKS_GENERATED_BODY()

    // 세 소속 bit다(UE DetectAllFlags).
    static uint8 DetectAllFlags() noexcept;

    // 켜진 소속의 bit다(UE GetAsFlags).
    uint8 Flags() const noexcept;

    bool ShouldDetectAll() const noexcept {
        return detectEnemies && detectNeutrals && detectFriendlies;
    }

    // a가 b를 감지하는지다: flags가 전부면 참, 아니면 a가 b를 대하는 태도 bit가 켜졌는지다.
    static bool ShouldSenseTeam(GenericTeamId a, GenericTeamId b, uint8 flags) noexcept;

    // teamAgent(IGenericTeamAgent Actor — 없으면 Neutral bit)가 target을 감지하는지다(UE
    // ShouldSenseTeam(const IGenericTeamAgentInterface*, const AActor&, uint8)).
    static bool ShouldSenseTeam(World& world, ObjectHandle teamAgent, ObjectHandle target,
                                uint8 flags) noexcept;

    // 적(Hostile)을 감지한다.
    ROCKS_PROPERTY(Edit, Category = "Sense", Help = "Detect hostile actors.")
    bool detectEnemies = false;
    // 중립(Neutral)을 감지한다.
    ROCKS_PROPERTY(Edit, Category = "Sense", Help = "Detect neutral actors.")
    bool detectNeutrals = false;
    // 아군(Friendly)을 감지한다.
    ROCKS_PROPERTY(Edit, Category = "Sense", Help = "Detect friendly actors.")
    bool detectFriendlies = false;
};

} // namespace rocks
