#pragma once

#include <Core/Text/StringView.h>
#include <Localization/Loc.h>

namespace rocks::editor {

// 저장된 배치가 이 이름으로 창을 찾으므로 바꾸지 않는다.
inline constexpr StringView AssistantPanelId = "AgentChat";
inline constexpr TextLiteral AssistantPanelName = Loc("EditorAgent.Panel.Name", "Assistant");

} // namespace rocks::editor
