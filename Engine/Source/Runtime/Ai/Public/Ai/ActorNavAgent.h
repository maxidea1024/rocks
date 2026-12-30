#pragma once

#include <Core/Optional.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/NavAgentProperties.h>

namespace rocks {

class World;

// actor가 navmesh 질의에 쓰는 agent 값이다(UE INavAgentInterface — Docs/Design/AiRuntime 12.3절).
// Controller는 그 Pawn으로 바꾸고, Pawn은 이동 컴포넌트가 NavMovementComponent면 경로용 agent
// 값이다. 그 밖의 Actor, 없어진 Actor, 이동 컴포넌트가 없는 Pawn은 빈 값이다.
//
// 사용 예:
//   auto agent = FindActorNavAgent(world, npc);
//   auto path = navigation->FindPath(query, agent.HasValue() ? agent.Value()
//                                                             : NavAgentProperties{});
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_AI_API Optional<NavAgentProperties> FindActorNavAgent(World& world,
                                                            ObjectHandle actor) noexcept;

} // namespace rocks
