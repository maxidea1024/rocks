#include <EditorFramework/Shell/MissingPluginText.h>

#include <Core/Text/Path.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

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

} // namespace

Text MissingPluginText(const Text& asset, const PluginTypeOwner& owner,
                       StringView projectFile) noexcept {
    const Text title = Text::FromValue(owner.pluginTitle);
    switch (owner.state) {
    case PluginTypeState::Disabled: {
        const auto file = Path::FileName(projectFile);
        return Text::Format(DisabledText,
                            {{"Asset", asset.Clone()},
                             {"Plugin", title.Clone()},
                             {"ProjectFile", Text::FromValue(file ? file.Value() : projectFile)}});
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

StringView MissingPluginReason(PluginTypeState state) noexcept {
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

} // namespace rocks::editor
