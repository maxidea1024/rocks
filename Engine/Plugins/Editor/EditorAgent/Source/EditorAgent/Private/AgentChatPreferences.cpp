#include "AgentChatPreferences.h"

#include "AgentChatMode.h"
#include "EditorAgentLog.h"

#include <Config/ConfigContext.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorAgent/AgentChatUserSettings.generated.h>
#include <Platform/File.h>

namespace rocks::editor {

namespace {

constexpr StringView SettingsBranch = "Editor";
constexpr StringView SettingsSection = "AIAgent";
constexpr StringView ShowsChatsSetting = "Editor.AIAgent.showsChats";
constexpr StringView AllowedProgramsSetting = "Editor.AIAgent.allowedPrograms";
constexpr usize KeyHashBytes = 16;
constexpr usize MaxShownKeyBytes = 160;

bool Has(const Array<String>& keys, StringView key) noexcept {
    for (const String& known : keys) {
        if (known.View() == key) {
            return true;
        }
    }

    return false;
}

} // namespace

bool IsAgentSettingSetByProject(const config::ConfigContext& config, StringView field,
                                Allocator& allocator) noexcept {
    Array<config::ConfigSourceRef> sources(allocator);
    if (!config.GetSources(SettingsBranch, SettingsSection, field, sources)) {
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

AgentChatPreferences::AgentChatPreferences(Allocator& allocator) noexcept
    : allocator_(allocator), writer_(LogEditorAgent, "assistant"), extraInstructions_(allocator),
      stored_(allocator), allowed_(allocator) {
}

bool AgentChatPreferences::IsOwn(StringView field) const noexcept {
    return !IsAgentSettingSetByProject(*config_, field, allocator_);
}

void AgentChatPreferences::Update(config::ConfigContext* config) noexcept {
    if (config != config_) {
        writer_.Detach();
        config_ = config;
    }

    const auto* settings =
        config == nullptr ? nullptr
                          : static_cast<const AgentChatUserSettings*>(
                                config->FindSettings(GeneratedType<AgentChatUserSettings>::Id()));
    if (settings == nullptr) {
        return;
    }

    sendKey_ = settings->sendKey;
    look_ = settings->look;
    attachSelection_ = settings->attachSelection;
    showsChats_ = settings->showsChats;
    const AgentChatUserSettings defaults(allocator_);
    defaultMode_ = settings->defaultMode;
    if (defaultMode_ != defaults.defaultMode && !IsOwn("defaultMode")) {
        defaultMode_ = defaults.defaultMode;
    }

    levelToolsOnly_ = settings->levelOnlyTools;
    if (extraInstructions_.View() != settings->extraInstructions.View()) {
        static_cast<void>(extraInstructions_.TryAssign(settings->extraInstructions.View()));
    }

    if (!extraInstructions_.IsEmpty() && !IsOwn("extraInstructions")) {
        extraInstructions_.Clear();
    }

    stored_.Clear();
    if (settings->allowedPrograms.IsEmpty() || !IsOwn("allowedPrograms")) {
        return;
    }

    for (const String& key : settings->allowedPrograms) {
        auto copy = key.TryClone(allocator_);
        if (copy) {
            static_cast<void>(stored_.TryPushBack(Move(copy.Value())));
        }
    }
}

StringView AgentChatPreferences::DefaultMode() const noexcept {
    switch (defaultMode_) {
    case AgentChatDefaultMode::Manual:
        return AgentChatMode::Manual;
    case AgentChatDefaultMode::EditLevel:
        return AgentChatMode::Level;
    case AgentChatDefaultMode::AcceptEdits:
        return AgentChatMode::Files;
    case AgentChatDefaultMode::Plan:
        return AgentChatMode::Plan;
    case AgentChatDefaultMode::Auto:
        return AgentChatMode::Auto;
    }

    return AgentChatMode::Level;
}

void AgentChatPreferences::SetShowsChats(bool shows) noexcept {
    showsChats_ = shows;
    if (config_ != nullptr && writer_.Attach(*config_, platform::PhysicalFileSystem(),
                                             GeneratedType<AgentChatUserSettings>::Id())) {
        // 저장하지 못한 까닭은 writer가 로그로 남긴다.
        static_cast<void>(writer_.Write(ShowsChatsSetting, shows ? "true" : "false"));
    }
}

Result<void> AgentChatPreferences::WriteKey(const AgentChatCommand& command, StringView commandLine,
                                            String& out) const noexcept {
    // 사람이 알아볼 글 뒤에 정확한 값의 해시를 붙인다. 확장이 품은 Claude Code의 경로는 판마다
    // 바뀌므로 경로를 넣지 않는다.
    const StringView program = commandLine.IsEmpty() ? StringView("claude") : command.found.View();
    StringBuilder<512> exact(allocator_);
    exact.Append(program)
        .Append("\n")
        .Append(commandLine)
        .Append("\n")
        .Append(command.directory.View());
    const StringView bytes = exact.View();
    char hex[ContentHash::HexBytes + 1];
    ContentHasher::Hash(
        Span<const uint8>(reinterpret_cast<const uint8*>(bytes.Data()), bytes.ByteCount()))
        .ToHex(hex);
    StringBuilder<512> shown(allocator_);
    shown.Append(commandLine.IsEmpty() ? StringView("Claude Code") : commandLine)
        .Append(" in ")
        .Append(command.directory.View());
    StringBuilder<512> key(allocator_);
    // 설정의 목록 표기에서 뜻이 있는 글자는 쓰지 않는다.
    const StringView text = shown.View().LeftBytesAtCodePoint(MaxShownKeyBytes);
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char character = text.Data()[index];
        const bool special = StringView(",\"'()[]{}=\\").Contains(StringView(&character, 1)) ||
                             static_cast<uint8>(character) < 0x20;
        const char plain = character == '\\' ? '/' : special ? ' ' : character;
        key.Append(StringView(&plain, 1));
    }

    key.Append(" #").Append(StringView(hex, KeyHashBytes));
    if (exact.HasFailed() || shown.HasFailed() || key.HasFailed()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return out.TryAssign(key.View());
}

bool AgentChatPreferences::Allows(const AgentChatCommand& command,
                                  StringView commandLine) const noexcept {
    String key(allocator_);
    if (!WriteKey(command, commandLine, key)) {
        return false;
    }

    return Has(stored_, key.View()) || Has(allowed_, key.View());
}

void AgentChatPreferences::Allow(const AgentChatCommand& command, StringView commandLine) noexcept {
    String key(allocator_);
    if (Allows(command, commandLine) || !WriteKey(command, commandLine, key)) {
        return;
    }

    StringBuilder<1024> list(allocator_);
    for (const String& known : stored_) {
        list.Append(known.View()).Append(",");
    }

    list.Append(key.View());
    const bool saved = config_ != nullptr &&
                       writer_.Attach(*config_, platform::PhysicalFileSystem(),
                                      GeneratedType<AgentChatUserSettings>::Id()) &&
                       writer_.Write(AllowedProgramsSetting, list.View());
    // 저장한 것은 설정만 따른다. 설정에서 지우면 바로 다시 묻는다.
    static_cast<void>((saved ? stored_ : allowed_).TryPushBack(Move(key)));
}

} // namespace rocks::editor
