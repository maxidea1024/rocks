using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Rocks Strata, the engine editor (Docs/Design/RocksStrata section 6.1, counterpart of UE's Engine/Source/UnrealEditor.Target.cs). An Editor
// target: Modular link (engine and editor modules are shared libraries), Debug and Development only. Build with
// `dotnet msbuild Rocks.proj /t:Build /p:RocksTarget=RocksStrata /p:Configuration=Development`.
public sealed class RocksStrataTarget : TargetRules
{
    public override string Name => "RocksStrata";

    public override TargetType Type => TargetType.Editor;

    public override IReadOnlyList<string> Modules => ["RocksStrata"];

    // The plugins this list turns on are carried by the editor executable. The open project decides which of them start: a plugin the project does
    // not enable stays out of the module table (Docs/Design/BuildTargets section 3.13). UnrealExchange and the two UI samples are off by default
    // (enabledByDefault false). They are listed so that projects can enable them, and so that text-sync, which starts every carried plugin, finds
    // their reflection types and writes their source texts (Docs/Design/RocksStrata section 40.14 item 7). RenderTrace adds its material node to the
    // material editor for projects that enable it (Docs/Design/MaterialSystem section 21.4). PlantGraph is off by default as well: it is listed for
    // projects that grow their own plants (Docs/Design/Foliage chapter 15). ScreenCanvas is listed for projects that draw on the screen from Sparks
    // (Docs/Design/ScreenCanvas.ko.md chapter 12).
    public override IReadOnlyList<PluginReference> Plugins =>
        [new("UnrealExchange", true), new("UiInventorySample", true), new("UiConversationSample", true), new("RenderTrace", true), new("Foliage", true), new("PlantGraph", true), new("ScreenCanvas", true)];

    // The Editor variant of the installed SDK is this target, so it builds every engine plugin. A project can then enable a plugin that is off here
    // (Docs/Design/BuildTargets section 3.14).
    public override bool CarryAllEnginePlugins => true;

    // The development shader provider starts ShaderCompileWorker (Docs/Design/ShaderSystem section 16.1 SSD19). The worker is built before the
    // editor with its own rules and output (Docs/Design/BuildTargets section 3.11); the editor finds it in the sibling output. SparksCli is the
    // Sparks compiler that the script save path runs (Docs/Design/ScriptRuntime/33-EI6d.ko.md section 32.89 f3-D2).
    public override IReadOnlyList<PrerequisiteTarget> PrerequisiteTargets =>
    [
        new("ShaderCompileWorker")
        {
            Platforms = [NativePlatform.Windows, NativePlatform.MacOS],
            Configurations = [NativeConfiguration.Debug, NativeConfiguration.Development]
        },
        // The lighting bake starts IgnisWorker (Docs/Design/Ignis section 14.10.12).
        new("IgnisWorker")
        {
            Platforms = [NativePlatform.Windows, NativePlatform.MacOS],
            Configurations = [NativeConfiguration.Debug, NativeConfiguration.Development]
        },
        new("SparksCli")
        {
            Platforms = [NativePlatform.Windows, NativePlatform.MacOS],
            Configurations = [NativeConfiguration.Debug, NativeConfiguration.Development]
        },
        // AI agents reach the editor through this program (Docs/Design/EditorAgent/README.ko.md, plugin EditorAgent).
        new("RocksAgent")
        {
            Platforms = [NativePlatform.Windows, NativePlatform.MacOS],
            Configurations = [NativeConfiguration.Debug, NativeConfiguration.Development]
        }
    ];
}
