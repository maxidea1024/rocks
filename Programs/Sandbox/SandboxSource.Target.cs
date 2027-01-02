using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Sandbox with editor data: the editor asset source mode (--editor-source=<project>) runs the engine on packages that the source cooks on demand
// (Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md STD217). Build with `dotnet msbuild Rocks.proj /t:Build /p:RocksTarget=SandboxSource`.
// The Game target Sandbox has no editor data, so the cook modules of the source cannot build there; UE runs uncooked content from the editor
// executable (-game) for the same reason.
public sealed class SandboxSourceTarget : TargetRules
{
    public override string Name => "SandboxSource";

    // Development executable (not subject to the Release exclusion policy); the source reads and writes editor data.
    public override TargetType Type => TargetType.Program;

    public override bool WithEditorData => true;

    public override IReadOnlyList<string> Modules => ["SandboxSource"];

    // The plugins that TestContent enables: the source opens and cooks packages whose types these modules define (Docs/Design/UiToolkit
    // section 53.7.5). RenderTrace: its material node (Docs/Design/MaterialSystem section 21.4). ScreenCanvas: the --screen-canvas sample links it.
    public override IReadOnlyList<PluginReference> Plugins => [new("UiInventorySample", true), new("UiConversationSample", true), new("RenderTrace", true), new("Foliage", true), new("ScreenCanvas", true), new("TextureGraph", true)];

    public override bool CheckPublicHeaders => true;

    // The source cooks materials with the development shader provider, which starts ShaderCompileWorker (the same prerequisite as Sandbox).
    public override IReadOnlyList<PrerequisiteTarget> PrerequisiteTargets =>
    [
        new("ShaderCompileWorker")
        {
            Platforms = [NativePlatform.Windows, NativePlatform.MacOS],
            Configurations = [NativeConfiguration.Debug, NativeConfiguration.Development]
        }
    ];
}
