using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Parts of a console window (Docs/Design/GameConsole.ko.md section 2): the output log list, the console line history, the sink that writes console
// output to the log, and the object that runs a line. Rocks Strata and the in-game console share them. It is a Runtime module because Release games
// do not link Developer modules, and ClientOnly because servers have no UI.
public sealed class ConsoleUi : EngineModuleRules
{
    protected override string ModuleName => "ConsoleUi";

    protected override ModuleType ModuleType => ModuleType.ClientOnly;

    // Config: a console line runs in a settings context. Localization: the text of the output log is in its public header.
    protected override string[] PublicDependencies => ["UiFramework", "Config", "Localization"];

    // PlatformBase: the history file.
    protected override string[] PrivateDependencies => ["PlatformBase"];
}
