#include "ShellMissingPlugins.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/MissingPluginText.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Projects/ProjectPluginSet.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

// 사용자가 플러그인 이름과 할 일을 읽을 만큼 오래 둔다(초).
constexpr float MissingPluginExpire = 10.0f;

constexpr TextLiteral ReadOnlyText =
    Loc("Shell.MissingPlugins.ReadOnly",
        "Its objects were left out and the level is open read-only, so nothing is lost.");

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
    return MissingPluginText(Text::FromValue(level), plugin.owner, plugins_.ProjectFile());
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
                     MissingPluginReason(plugin.owner.state));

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
