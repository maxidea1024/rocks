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

// 위치와 각도에 쓰는 수다. 0.01까지만 남기고 -0을 없앤다.
double AgentShortNumber(double value) noexcept;
// Actor의 번호다(엔티티 GUID로 이어 붙인다).
uint32 AgentActorId(World& world, AgentObjectIds& ids, ObjectHandle actor) noexcept;
// 레벨이나 로그의 글을 한 낱말로 쓴다. 프로젝트가 정하는 글이라 그대로 믿지 않는다: 제어 문자와
// 줄바꿈은 빈칸, `<`와 `>`는 괄호로 바꾸고 maxBytes에서 자른다. 이름에 적은 글이 문맥의 끝이나 새
// 지시로 읽히지 않게 하려는 것이다.
inline constexpr usize AgentWordBytes = 80;
void WriteAgentWord(StringView text, StringBuilderBase& out,
                    usize maxBytes = AgentWordBytes) noexcept;
// Actor의 label이나 그 밖의 객체 이름을 쓴다.
void WriteAgentLabel(World& world, ObjectHandle object, StringBuilderBase& out) noexcept;
// `이름:타입`을 쓴다. Actor는 label, 그 밖은 객체 이름이다. 둘이 같으면 한 번만 쓴다.
void WriteAgentName(World& world, ObjectHandle object, StringBuilderBase& out) noexcept;
// 줄 끝 없이 Actor 한 줄을 쓴다: 번호, 이름:타입, 월드 위치, 부모.
void WriteAgentActorLine(World& world, AgentObjectIds& ids, ObjectHandle actor,
                         StringBuilderBase& out) noexcept;
// object의 타입 도구 이름을 쓴다.
void WriteAgentTypeName(World& world, ObjectHandle object, StringBuilderBase& out) noexcept;

} // namespace rocks::editor
