#pragma once

#include "AgentObjectIds.h"

#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <World/World.h>

namespace rocks::editor {

// `edit` 도구가 하려는 일을 사람이 읽을 줄로 쓴다. 레벨은 바꾸지 않는다. 허락을 묻는 카드가 보인다.
//
//   Lamp: intensity → 3, at → [0,0,200]
//   + PointLightActor "Lamp 2"
//   + PointLightComponent → Crate
//   − Old Lamp
//
// 게임 스레드 전용이다. 모르는 번호나 이 호출이 만들 객체의 별명은 받은 글 그대로 쓴다.
void WriteAgentEditSummary(World& world, const AgentObjectIds& ids, JsonValue arguments,
                           StringBuilderBase& out) noexcept;

} // namespace rocks::editor
