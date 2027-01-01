using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// The in-game console window (Docs/Design/GameConsole.ko.md section 4): a key opens a window over the game view that shows the log and runs console
// lines. The counterpart of the UE UConsole. ClientOnly because servers have no UI. The host owns the console and adds it to its game viewport; a
// game that does not add it pays nothing.
public sealed class GameConsole : EngineModuleRules
{
    protected override string ModuleName => "GameConsole";

    protected override ModuleType ModuleType => ModuleType.ClientOnly;

    // UiFramework: the clipboard and the text shaper of the window. Config: the settings context that runs the lines.
    protected override string[] PublicDependencies => ["UiFramework", "Config", "Input"];

    // InputActions: the names of the keys that open the console.
    protected override string[] PrivateDependencies => ["ConsoleUi", "InputActions", "PlatformBase", "UiWorld"];
}
