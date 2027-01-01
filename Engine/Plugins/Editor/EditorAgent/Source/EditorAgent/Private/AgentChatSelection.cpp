#include "AgentChatSelection.h"

#include "AgentChatPreferences.h"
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

constexpr StringView CustomAgentsField = "customAgents";
constexpr StringView AgentSetting = "Editor.AIAgent.agent";

struct Preset {
    StringView name;
    StringView command;
    // 설치하는 명령이다. 운영 체제마다 다르면 안내 주소다.
    StringView install;
    // 터미널에서 로그인하는 명령이다. Claude Code의 것은 찾은 프로그램 뒤에 붙인다.
    StringView signIn;
};

// 명령은 ACP 등록부(https://agentclientprotocol.com)의 것이다. Codex만 이어 주는 npm 패키지를 받아
// 실행한다.
constexpr Preset Presets[] = {
    {"Claude Code", "", "npm install -g @anthropic-ai/claude-code", "auth login"},
    {"Codex", "npx -y @agentclientprotocol/codex-acp", "https://nodejs.org",
     "npx -y @openai/codex login"},
    {"Gemini CLI", "gemini --acp", "npm install -g @google/gemini-cli", "gemini"},
    {"GitHub Copilot", "copilot --acp", "npm install -g @github/copilot", "copilot login"},
    {"Cursor", "cursor-agent acp", "https://cursor.com/cli", "cursor-agent login"},
    {"OpenCode", "opencode acp", "npm install -g opencode-ai", "opencode auth login"},
};

const AgentChatUserSettings* FindSettings(const config::ConfigContext* config) noexcept {
    return config == nullptr ? nullptr
                             : static_cast<const AgentChatUserSettings*>(config->FindSettings(
                                   GeneratedType<AgentChatUserSettings>::Id()));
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

    if (IsAgentSettingSetByProject(*config, CustomAgentsField, allocator_)) {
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

StringView AgentChatSelection::InstallHelp(StringView name) noexcept {
    for (const Preset& preset : Presets) {
        if (preset.name == name) {
            return preset.install;
        }
    }

    return {};
}

void AgentChatSelection::WriteSignIn(StringView name, StringView command, StringView program,
                                     StringBuilderBase& out) noexcept {
    for (const Preset& preset : Presets) {
        // 사용자가 명령을 바꾼 에이전트는 로그인하는 법도 다를 수 있다.
        if (preset.name != name || preset.command != command) {
            continue;
        }

        if (command.IsEmpty()) {
            // PowerShell은 따옴표로 시작하는 줄을 명령으로 읽지 않는다.
            out.Append(ROCKS_PLATFORM_WINDOWS && program.StartsWith("\"") ? "& " : "");
            out.Append(program.IsEmpty() ? StringView("claude") : program).Append(" ");
        }

        out.Append(preset.signIn);
        return;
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
