#include <Gameplay/Ai/GenericTeamId.h>
#include <Gameplay/Ai/IGenericTeamAgent.generated.h>
#include <Gameplay/Ai/IGenericTeamAgent.h>
#include <Object/Interface.h>
#include <Platform/Atomics.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// team 번호와 태도 판정이다(Docs/Design/AiRuntime 9.2절 — UE AIInterfaces.cpp).
namespace rocks {

namespace {

// 기본 판정이다(UE DefaultTeamAttitudeSolver): 번호가 다르면 Hostile, 같으면 Friendly.
TeamAttitude DefaultTeamAttitude(GenericTeamId a, GenericTeamId b) noexcept {
    return a != b ? TeamAttitude::Hostile : TeamAttitude::Friendly;
}

// 판정 함수다(UE 정적 AttitudeSolverImpl — AID51). 프로세스 하나에 하나이고 atomic이다.
constinit platform::Atomic<TeamAttitudeSolver> TeamAttitudeSolverSlot(&DefaultTeamAttitude);

// handle의 IGenericTeamAgent로 function을 부른다. 살아 있는 agent가 아니면 거짓이다.
template <class Function>
bool WithTeamAgent(World& world, ObjectHandle actor, Function&& function) noexcept {
    if (actor.IsNull()) {
        return false;
    }

    auto borrow = world.Resolve<Object>(actor);
    if (!borrow) {
        return false;
    }

    auto agent = ObjectCast<IGenericTeamAgent>(borrow.Value());
    if (!agent || agent.Value() == nullptr) {
        return false;
    }

    function(*agent.Value());
    return true;
}

} // namespace

TeamAttitude GenericTeamId::Attitude(GenericTeamId a, GenericTeamId b) noexcept {
    const TeamAttitudeSolver solver = TeamAttitudeSolverSlot.Load<platform::MemoryOrder::Acquire>();
    return solver != nullptr ? solver(a, b) : TeamAttitude::Neutral;
}

void GenericTeamId::SetAttitudeSolver(TeamAttitudeSolver solver) noexcept {
    TeamAttitudeSolverSlot.Store<platform::MemoryOrder::Release>(solver);
}

void GenericTeamId::ResetAttitudeSolver() noexcept {
    TeamAttitudeSolverSlot.Store<platform::MemoryOrder::Release>(&DefaultTeamAttitude);
}

GenericTeamId GenericTeamId::TeamIdentifier(World& world, ObjectHandle actor) noexcept {
    GenericTeamId team = NoTeam();
    (void)WithTeamAgent(world, actor,
                        [&](const IGenericTeamAgent& agent) noexcept { team = agent.TeamId(); });
    return team;
}

TeamAttitude GenericTeamId::Attitude(World& world, ObjectHandle a, ObjectHandle b) noexcept {
    // UE GetAttitude(const AActor*, const AActor*): a가 agent가 아니거나 b가 없으면 Neutral.
    if (b.IsNull() || !static_cast<bool>(world.With<Actor>(b, [](Actor&) noexcept {}))) {
        return TeamAttitude::Neutral;
    }

    TeamAttitude attitude = TeamAttitude::Neutral;
    (void)WithTeamAgent(world, a, [&](const IGenericTeamAgent& agent) noexcept {
        attitude = agent.TeamAttitudeTowards(world, b);
    });
    return attitude;
}

TeamAttitude IGenericTeamAgent::TeamAttitudeTowards(World& world,
                                                    ObjectHandle other) const noexcept {
    // UE GetTeamAttitudeTowards: other가 agent면 두 team의 판정, 아니면 Neutral.
    TeamAttitude attitude = TeamAttitude::Neutral;
    const GenericTeamId self = TeamId();
    (void)WithTeamAgent(world, other, [&](const IGenericTeamAgent& agent) noexcept {
        attitude = GenericTeamId::Attitude(self, agent.TeamId());
    });
    return attitude;
}

} // namespace rocks
