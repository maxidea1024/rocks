#pragma once

#include "AgentObjectIds.h"

#include <Core/Text/StringBuilder.h>
#include <World/World.h>

namespace rocks::editor {

// 객체를 에이전트에게 보이는 짧은 글로 쓴다. 게임 스레드 전용이다. 읽지 못한 객체는 `?`로 쓴다.
//
// 사용 예:
//   WriteAgentActorLine(world, ids, actor, out);
//   // #12 Lamp:PointLight @100,0,200 ^#3

// Actor의 번호다(엔티티 GUID로 이어 붙인다).
uint32 AgentActorId(World& world, AgentObjectIds& ids, ObjectHandle actor) noexcept;
// `이름:타입`을 쓴다. Actor는 label, 그 밖은 객체 이름이다. 둘이 같으면 한 번만 쓴다.
void WriteAgentName(World& world, ObjectHandle object, StringBuilderBase& out) noexcept;
// 줄 끝 없이 Actor 한 줄을 쓴다: 번호, 이름:타입, 월드 위치, 부모.
void WriteAgentActorLine(World& world, AgentObjectIds& ids, ObjectHandle actor,
                         StringBuilderBase& out) noexcept;
// object의 타입 도구 이름을 쓴다.
void WriteAgentTypeName(World& world, ObjectHandle object, StringBuilderBase& out) noexcept;

} // namespace rocks::editor
