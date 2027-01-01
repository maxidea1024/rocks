#pragma once

#include "AgentChatCommand.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorAgent/AgentChatUserSettings.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 프로젝트의 설정 파일이 field를 정했는지다. 알 수 없으면 참이다. 에이전트가 무엇을 실행하고 묻지
// 않고 할지는 사용자만 정하므로, 참이면 그 값을 쓰지 않는다.
bool IsAgentSettingSetByProject(const config::ConfigContext& config, StringView field,
                                Allocator& allocator) noexcept;

// Assistant 창의 사용자 설정을 읽고 쓴다(AgentChatUserSettings). 에이전트의 목록은
// AgentChatSelection이 맡는다.
//
// 게임 스레드 전용이다. 설정이 없으면(시험, 프로젝트 없는 실행) 기본값이고 바꾼 것은 이번 실행에만
// 남는다.
class AgentChatPreferences final {
public:
    explicit AgentChatPreferences(Allocator& allocator) noexcept;
    AgentChatPreferences(const AgentChatPreferences&) = delete;
    AgentChatPreferences& operator=(const AgentChatPreferences&) = delete;

    // 설정을 다시 읽는다. 프레임마다 부른다. config는 다음 Update까지 유효해야 한다.
    void Update(config::ConfigContext* config) noexcept;

    // 새 대화의 모드다(AgentChatMode).
    StringView DefaultMode() const noexcept;

    bool LevelToolsOnly() const noexcept {
        return levelToolsOnly_;
    }

    StringView ExtraInstructions() const noexcept {
        return extraInstructions_.View();
    }

    AgentChatSendKey SendKey() const noexcept {
        return sendKey_;
    }

    AgentChatLook Look() const noexcept {
        return preview_ ? *preview_ : look_;
    }

    // 설정은 두고 이 모양으로 보인다. 비면 설정대로다. self-test가 쓴다.
    void Preview(Optional<AgentChatLook> look) noexcept {
        preview_ = look;
    }

    bool AttachesSelection() const noexcept {
        return attachSelection_;
    }

    bool ShowsChats() const noexcept {
        return showsChats_;
    }

    void SetShowsChats(bool shows) noexcept;

    // 사용자가 이 프로젝트에서 이 프로그램을 실행해도 된다고 정했는지다. command는
    // BuildAgentChatCommand가 채운 것이고 commandLine은 그때 준 것이다.
    bool Allows(const AgentChatCommand& command, StringView commandLine) const noexcept;
    void Allow(const AgentChatCommand& command, StringView commandLine) noexcept;

private:
    Result<void> WriteKey(const AgentChatCommand& command, StringView commandLine,
                          String& out) const noexcept;
    bool IsOwn(StringView field) const noexcept;

    Allocator& allocator_;
    config::ConfigContext* config_ = nullptr;
    UserSettingsWriter writer_;
    AgentChatDefaultMode defaultMode_ = AgentChatDefaultMode::EditLevel;
    AgentChatSendKey sendKey_ = AgentChatSendKey::Enter;
    AgentChatLook look_ = AgentChatLook::Solid;
    Optional<AgentChatLook> preview_;
    bool levelToolsOnly_ = false;
    bool attachSelection_ = true;
    bool showsChats_ = false;
    String extraInstructions_;
    // 설정에 있는 열쇠다.
    Array<String> stored_;
    // 이번 실행에서 허락한 열쇠다. 저장하지 못해도 이번 실행에서는 다시 묻지 않는다.
    Array<String> allowed_;
};

} // namespace rocks::editor
