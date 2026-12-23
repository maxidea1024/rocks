using Rocks.Build;
using Rocks.Build.Rules;

// Draws the subtitles of a World in the game viewport (Docs/Design/AudioSystem section 3.59.4): SubtitleWidget, the world subsystem that feeds
// it from SubtitleWorldSubsystem, and the setting that picks the widget asset. Kept apart from EngineAudio so servers that link the audio
// system do not link the UI.
public sealed class SubtitleUi : EngineModuleRules
{
    protected override string ModuleName => "SubtitleUi";

    // UiWidget: SubtitleWidget derives from UserWidget. AudioAssets: the subtitle types of its interface.
    protected override string[] PublicDependencies => ["World", "UiWidget", "AudioAssets", "EngineAudio", "UiWorld"];

    // AssetRuntime: the widget asset the setting names. Config: the setting. ModuleLoader: the world subsystem catalog service.
    protected override string[] PrivateDependencies => ["Engine", "AssetRuntime", "Config", "ModuleLoader"];
}
