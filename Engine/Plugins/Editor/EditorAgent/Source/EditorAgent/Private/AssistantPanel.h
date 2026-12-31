#pragma once

#include "AgentChatLibrary.h"
#include "AgentChatPreferences.h"
#include "AgentChatSelection.h"
#include "AgentTools.h"

#include <EditorFramework/Panels/PanelContext.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::editor {
class EditorAgentService;
class AssistantPanel : public ui::Element {
public:
    struct Args {
        EditorAgentService& service;
        AgentChatLibrary& library;
        AgentChatSelection& agents;
        AgentChatPreferences& preferences;
        AgentTools& tools;
        ui::Platform platform;
    };
    AssistantPanel(const PanelContext& context, const Args& args) noexcept;
    Result<void> Initialize() noexcept;
    void Refresh() noexcept;
    bool NeedsRefresh() const noexcept;
};
} // namespace rocks::editor
