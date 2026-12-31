#include "AgentChatSelection.h"

#include "EditorAgentLog.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAgent/AgentChatUserSettings.generated.h>
#include <EditorAgent/AgentChatUserSettings.h>
#include <Platform/File.h>

namespace rocks::editor {

namespace {

constexpr StringView SettingsBranch = "Editor";
constexpr StringView SettingsSection = "AIAgent";
constexpr StringView CustomAgentsField = "customAgents";
constexpr StringView AgentSetting = "Editor.AIAgent.agent";

struct Preset {
    StringView name;
    StringView command;
};

// 명령은 ACP 등록부(https://agentclientprotocol.com)의 것이다. Codex만 이어 주는 npm 패키지를 받아
// 실행한다.
constexpr Preset Presets[] = {
    {"Claude Code", ""},
    {"Codex", "npx -y @agentclientprotocol/codex-acp"},
    {"Gemini CLI", "gemini --acp"},
    {"GitHub Copilot", "copilot --acp"},
    {"Cursor", "cursor-agent acp"},
    {"OpenCode", "opencode acp"},
};

const AgentChatUserSettings* FindSettings(const config::ConfigContext* config) noexcept {
    return config == nullptr ? nullptr
                             : static_cast<const AgentChatUserSettings*>(config->FindSettings(
                                   GeneratedType<AgentChatUserSettings>::Id()));
}

// 프로젝트의 설정 파일이 customAgents를 건드렸는지다. 알 수 없으면 참이다.
bool IsSetByProject(const config::ConfigContext& config, Allocator& allocator) noexcept {
    Array<config::ConfigSourceRef> sources(allocator);
    if (!config.GetSources(SettingsBranch, SettingsSection, CustomAgentsField, sources)) {
        return true;
    }

    for (const config::ConfigSourceRef& source : sources) {
        if (source.layer >= config::ConfigLayer::Project &&
            source.layer < config::ConfigLayer::User) {
            return true;
        }
    }

    return false;
}

bool Put(Array<AgentChatAgent>& agents, Allocator& allocator, StringView name,
         StringView command) noexcept {
    for (AgentChatAgent& agent : agents) {
        if (agent.name.View() == name) {
            return static_cast<bool>(agent.command.TryAssign(command));
        }
    }

    AgentChatAgent agent(allocator);
    return agent.name.TryAssign(name) && agent.command.TryAssign(command) &&
           agents.TryPushBack(Move(agent));
}

bool IsSame(Span<const AgentChatAgent> left, Span<const AgentChatAgent> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].name.View() != right[index].name.View() ||
            left[index].command.View() != right[index].command.View()) {
            return false;
        }
    }

    return true;
}

Result<void> Save(config::ConfigContext& config, StringView name) noexcept {
    // 문자열 값은 따옴표 없이 그대로 쓴다.
    Result<void> saved = config::SetUserValue(config, AgentSetting, name);
    if (saved) {
        saved = config.Sync();
    }

    if (!saved) {
        return saved;
    }

    // 저장할 폴더가 없으면 이번 실행 동안만 남는다.
    if (auto written = config::SaveUserConfig(config, platform::PhysicalFileSystem());
        !written && written.Error() != ErrorCode::Unsupported) {
        Log::Error(LogEditorAgent, "The chosen agent could not be saved ({Error})",
                   ErrorCodeName(written.Error()));
    }

    return Result<void>::Success();
}

} // namespace

AgentChatSelection::AgentChatSelection(Allocator& allocator) noexcept
    : allocator_(allocator), agents_(allocator), chosen_(allocator), unsaved_(allocator) {
    static_cast<void>(Update(nullptr));
}

bool AgentChatSelection::ReadList(config::ConfigContext* config,
                                  Array<AgentChatAgent>& out) noexcept {
    for (const Preset& preset : Presets) {
        if (!Put(out, allocator_, preset.name, preset.command)) {
            return false;
        }
    }

    const AgentChatUserSettings* const settings = FindSettings(config);
    if (settings == nullptr || settings->customAgents.IsEmpty()) {
        return true;
    }

    if (IsSetByProject(*config, allocator_)) {
        if (!ignoredNoted_) {
            Log::Warning(LogEditorAgent, "The custom agents are not used because the project's "
                                         "settings set them. Only your own settings can.");
            ignoredNoted_ = true;
        }

        return true;
    }

    for (const AgentChatCustomAgent& custom : settings->customAgents) {
        const StringView name = custom.name.View().TrimAscii();
        const StringView command = custom.command.View().TrimAscii();
        // 적는 중인 것은 건너뛴다.
        if (!name.IsEmpty() && !command.IsEmpty() && !Put(out, allocator_, name, command)) {
            return false;
        }
    }

    return true;
}

bool AgentChatSelection::Update(config::ConfigContext* config) noexcept {
    config_ = config;
    Array<AgentChatAgent> agents(allocator_);
    if (!ReadList(config, agents)) {
        Log::Error(LogEditorAgent, "The agent list could not be read");
        return false;
    }

    if (!IsSame(agents.View(), agents_.View())) {
        agents_ = Move(agents);
        ++revision_;
    }

    const AgentChatUserSettings* const settings = FindSettings(config);
    const StringView wanted =
        settings != nullptr && unsaved_.IsEmpty() ? settings->agent.View() : unsaved_.View();
    const AgentChatAgent* found = &agents_[0];
    for (const AgentChatAgent& agent : agents_) {
        if (agent.name.View() == wanted) {
            found = &agent;
        }
    }

    if (chosen_.name.View() == found->name.View() &&
        chosen_.command.View() == found->command.View()) {
        return false;
    }

    ++revision_;
    if (!chosen_.name.TryAssign(found->name.View()) ||
        !chosen_.command.TryAssign(found->command.View())) {
        // 이름과 명령이 어긋난 채 두면 다른 프로그램을 띄운다.
        chosen_.name.Clear();
        chosen_.command.Clear();
    }

    return true;
}

void AgentChatSelection::Choose(usize index) noexcept {
    if (index >= agents_.Size()) {
        return;
    }

    ++revision_;
    unsaved_.Clear();
    const StringView name = agents_[index].name.View();
    Result<void> saved = FindSettings(config_) != nullptr
                             ? Save(*config_, name)
                             : Result<void>::Failure(ErrorCode::NotFound);
    if (!saved && !unsaved_.TryAssign(name)) {
        unsaved_.Clear();
    }
}

usize AgentChatSelection::ChosenIndex() const noexcept {
    for (usize index = 0; index < agents_.Size(); ++index) {
        if (agents_[index].name.View() == chosen_.name.View()) {
            return index;
        }
    }

    return 0;
}

} // namespace rocks::editor
