#pragma once

#include <Base/Types.h>
#include <Gameplay/Ai/TeamAttitude.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;
struct GenericTeamId;

// 두 team의 태도를 정하는 함수다(UE FGenericTeamId::FAttitudeSolverFunction).
using TeamAttitudeSolver = TeamAttitude (*)(GenericTeamId a, GenericTeamId b) noexcept;

// team 번호다(UE FGenericTeamId — Docs/Design/AiRuntime 9.2절). NoTeamId(255)는 team 없음이다.
// IGenericTeamAgent가 돌려주고 perception이 소속 filter에 쓴다.
//
// 태도 판정 함수는 프로세스 하나에 하나다(AID51 — UE 정적 AttitudeSolverImpl). 게임 모듈이 시작할
// 때 SetAttitudeSolver로 건다. 기본 판정은 번호가 다르면 Hostile, 같으면 Friendly다(NoTeam끼리도
// Friendly — UE DefaultTeamAttitudeSolver).
//
// 사용 예:
//   GenericTeamId::SetAttitudeSolver(&MyGameAttitude);
//   if (GenericTeamId::Attitude(world, self, other) == TeamAttitude::Hostile) { ... }
//
// 스레드: 판정 함수 읽기·바꾸기는 atomic이다. Actor를 보는 함수는 World의 게임 스레드 전용이다.
ROCKS_STRUCT()
struct GenericTeamId {
    ROCKS_GENERATED_BODY()

    static constexpr uint8 NoTeamId = 255;

    static constexpr GenericTeamId NoTeam() noexcept {
        return GenericTeamId();
    }

    static constexpr GenericTeamId FromId(uint8 id) noexcept {
        GenericTeamId team;
        team.teamId = id;
        return team;
    }

    constexpr bool operator==(const GenericTeamId& other) const noexcept {
        return teamId == other.teamId;
    }

    constexpr bool operator!=(const GenericTeamId& other) const noexcept {
        return teamId != other.teamId;
    }

    // a가 b를 대하는 태도다(UE GetAttitude(FGenericTeamId, FGenericTeamId)). 판정 함수가 비었으면
    // Neutral이다.
    ROCKS_GAMEPLAY_API static TeamAttitude Attitude(GenericTeamId a, GenericTeamId b) noexcept;

    // 판정 함수를 바꾼다(UE SetAttitudeSolver). null이면 모든 쌍이 Neutral이다(UE 빈 TFunction).
    ROCKS_GAMEPLAY_API static void SetAttitudeSolver(TeamAttitudeSolver solver) noexcept;
    // 기본 판정 함수로 되돌린다(UE ResetAttitudeSolver).
    ROCKS_GAMEPLAY_API static void ResetAttitudeSolver() noexcept;

    // actor가 IGenericTeamAgent면 그 TeamId(), 아니면(없음·죽음 포함) NoTeam이다(UE
    // GetTeamIdentifier).
    ROCKS_GAMEPLAY_API static GenericTeamId TeamIdentifier(World& world,
                                                           ObjectHandle actor) noexcept;

    // a가 b를 대하는 태도다(UE GetAttitude(const AActor*, const AActor*)): a가 agent가 아니거나 b가
    // 살아 있는 Actor가 아니면 Neutral, 아니면 a의 TeamAttitudeTowards(b).
    ROCKS_GAMEPLAY_API static TeamAttitude Attitude(World& world, ObjectHandle a,
                                                    ObjectHandle b) noexcept;

    // team 번호다(UE TeamID).
    ROCKS_PROPERTY(Edit, Category = "Team", Help = "Team number. 255 means no team.")
    uint8 teamId = NoTeamId;
};

} // namespace rocks
