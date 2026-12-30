#pragma once

#include <Gameplay/Ai/GenericTeamId.h>
#include <Gameplay/Ai/TeamAttitude.h>
#include <Meta/Annotations.h>

namespace rocks {

class World;

// team에 속한 객체다(UE IGenericTeamAgentInterface — Docs/Design/AiRuntime 9.2절). AiController가
// 구현하고 게임 Pawn·Actor가 구현할 수 있다. perception 감각이 소속 filter(적·중립·아군)에 쓴다.
//
// 사용 예(구현):
//   GenericTeamId TeamId() const noexcept override {
//       return team_;
//   }
//
// 사용 예(판정):
//   if (const auto* agent = ObjectCast<IGenericTeamAgent>(object)) {
//       const TeamAttitude attitude = agent->TeamAttitudeTowards(world, otherActor);
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_GAMEPLAY_API IGenericTeamAgent {
    ROCKS_GENERATED_BODY()

public:
    // team을 정한다(UE SetGenericTeamId — 기본은 아무것도 하지 않는다).
    virtual void SetTeamId(GenericTeamId team) noexcept {
        (void)team;
    }

    // team이다(UE GetGenericTeamId — 기본 NoTeam).
    virtual GenericTeamId TeamId() const noexcept {
        return GenericTeamId::NoTeam();
    }

    // other(world의 Actor)를 대하는 태도다(UE GetTeamAttitudeTowards): other가 살아 있는 agent면 두
    // team의 판정, 아니면 Neutral이다. other를 Borrow로 찾으므로 handle과 World를 받는다(UE는
    // const AActor&).
    virtual TeamAttitude TeamAttitudeTowards(World& world, ObjectHandle other) const noexcept;

protected:
    ~IGenericTeamAgent() = default;
};

} // namespace rocks
