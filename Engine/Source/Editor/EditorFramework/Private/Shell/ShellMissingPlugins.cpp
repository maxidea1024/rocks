#include "ShellMissingPlugins.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Localization/Loc.h>
#include <Projects/ProjectPluginSet.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

// 사용자가 플러그인 이름과 할 일을 읽을 만큼 오래 둔다(초).
constexpr float MissingPluginExpire = 10.0f;

constexpr TextLiteral DisabledText =
    Loc("Shell.MissingPlugins.Disabled",
        "{Asset} needs the {Plugin} plugin, which this project turns off. Turn it on in "
        "{ProjectFile} and restart the editor.");
constexpr TextLiteral NotInBuildText =
    Loc("Shell.MissingPlugins.NotInBuild",
        "{Asset} needs the {Plugin} plugin, which is not part of this editor build.");
constexpr TextLiteral RetiredText =
    Loc("Shell.MissingPlugins.Retired",
        "{Asset} uses {Type}, which the {Plugin} plugin no longer has.");
constexpr TextLiteral NotStartedText =
    Loc("Shell.MissingPlugins.NotStarted",
        "{Asset} needs {Type} from the {Plugin} plugin, which did not start. See the log.");
constexpr TextLiteral ReadOnlyText =
    Loc("Shell.MissingPlugins.ReadOnly",
        "Its objects were left out and the level is open read-only, so nothing is lost.");

StringView StateReason(PluginTypeState state) noexcept {
    switch (state) {
    case PluginTypeState::Disabled:
        return "the project turns it off";
    case PluginTypeState::NotInBuild:
        return "it is not part of this editor build";
    case PluginTypeState::Retired:
        return "the plugin no longer has the type";
    case PluginTypeState::Available:
        break;
    }

    return "its module did not register the type";
}

} // namespace

ShellMissingPlugins::ShellMissingPlugins(Allocator& allocator, const ProjectPluginSet& plugins,
                                         const ModuleLoader& modules,
                                         EditorNotifications& notifications) noexcept
    : allocator_(allocator), plugins_(plugins), modules_(modules), notifications_(notifications),
      owners_(allocator) {
}

Result<void> ShellMissingPlugins::Collect(Span<const TypeId> types,
                                          Array<MissingPlugin>& found) noexcept {
    found.Clear();
    if (types.IsEmpty()) {
        return Result<void>::Success();
    }

    if (!read_) {
        if (auto read = owners_.Read(plugins_, modules_); !read) {
            return read;
        }

        read_ = true;
    }

    for (const TypeId& type : types) {
        const Optional<PluginTypeOwner> owner = owners_.Find(type);
        if (!owner.HasValue()) {
            continue;
        }

        bool known = false;
        for (MissingPlugin& plugin : found) {
            if (plugin.owner.plugin == owner->plugin && plugin.owner.state == owner->state) {
                ++plugin.types;
                known = true;
                break;
            }
        }

        if (!known) {
            if (auto pushed = found.TryPushBack(MissingPlugin{.owner = *owner, .types = 1});
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Text ShellMissingPlugins::LevelText(StringView level, const MissingPlugin& plugin) const noexcept {
    const PluginTypeOwner& owner = plugin.owner;
    const Text asset = Text::FromValue(level);
    const Text title = Text::FromValue(owner.pluginTitle);
    switch (owner.state) {
    case PluginTypeState::Disabled: {
        const auto file = Path::FileName(plugins_.ProjectFile());
        return Text::Format(
            DisabledText,
            {{"Asset", asset.Clone()},
             {"Plugin", title.Clone()},
             {"ProjectFile", Text::FromValue(file ? file.Value() : plugins_.ProjectFile())}});
    }
    case PluginTypeState::NotInBuild:
        return Text::Format(NotInBuildText, {{"Asset", asset.Clone()}, {"Plugin", title.Clone()}});
    case PluginTypeState::Retired:
        return Text::Format(RetiredText, {{"Asset", asset.Clone()},
                                          {"Type", Text::FromValue(owner.typeName)},
                                          {"Plugin", title.Clone()}});
    case PluginTypeState::Available:
        break;
    }

    return Text::Format(NotStartedText, {{"Asset", asset.Clone()},
                                         {"Type", Text::FromValue(owner.typeName)},
                                         {"Plugin", title.Clone()}});
}

void ShellMissingPlugins::ReportLevel(StringView level, Span<const TypeId> types) noexcept {
    Array<MissingPlugin> found(allocator_);
    if (auto collected = Collect(types, found); !collected) {
        Log::Warning(LogEditorFramework,
                     "The plugins of the types missing from level {Level} could not be found "
                     "({Error})",
                     level, ErrorCodeName(collected.Error()));
        return;
    }

    for (const MissingPlugin& plugin : found) {
        Log::Warning(LogEditorFramework,
                     "Level {Level} uses {Count} types of the {Plugin} plugin that are not "
                     "available, such as {Type}: {Reason}",
                     level, plugin.types, plugin.owner.pluginTitle, plugin.owner.typeName,
                     StateReason(plugin.owner.state));

        ui::NotificationInfo info(allocator_);
        info.text = LevelText(level, plugin);
        info.subText = Text(ReadOnlyText);
        info.defaultState = ui::NotificationCompletionState::Fail;
        info.expireDuration = MissingPluginExpire;
        if (notifications_.HasShowLog()) {
            (void)notifications_.AddShowLogLink(info);
        }

        // 더하지 못한 까닭은 Add가 Warning으로 남긴다(STD93).
        (void)notifications_.Add(Move(info));
    }
}

} // namespace rocks::editor
