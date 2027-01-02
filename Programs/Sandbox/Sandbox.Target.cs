using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Engine sample executable target. Build with `dotnet msbuild Rocks.proj /t:Build /p:RocksTarget=Sandbox`.
public sealed class SandboxTarget : TargetRules
{
    public override string Name => "Sandbox";

    public override IReadOnlyList<string> Modules => ["Sandbox"];

    public override bool CheckPublicHeaders => true;

    // Sandbox runs no Sparks program. It reaches ScriptGame only through the script bridge module of ScreenCanvas (Docs/Design/ScreenCanvas.ko.md
    // section 12.4), so it takes neither script source nor external script modules (Docs/Design/SparksRelease.ko.md section 6).
    public override ScriptEvalPolicy ScriptEval => ScriptEvalPolicy.Off;

    public override ExternalModulesPolicy ExternalModules => ExternalModulesPolicy.Off;

    // Engine plugins linked into the sample (Docs/Design/BuildTargets section 3.9): UiInventorySample, the inventory screen types the test
    // content project enables (Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md section 53.7.5 item 6 b), UiConversationSample, the
    // dialogue, chat and subtitle samples (53.09-Uh4Design.ko.md section 53.9.5), ScreenCanvas, which --screen-canvas
    // draws with (Docs/Design/ScreenCanvas), RenderTrace, whose material node the test content uses and whose
    // runtime module traces surface physical materials (Docs/Design/MaterialSystem section 21.8), and the NVIDIA DLSS and Intel XeSS temporal upscaler plugins
    // (Docs/Design/Renderer sections 50.7 UP3d and 50.8 UP4d — disabled by default, Windows only). The SDKs of the upscalers come from ThirdPartyBootstrap; without them only builds that reach the plugins fail, with the bootstrap hint.
    // AppleMetalFX is the MetalFX temporal upscaler (section 50.8b — disabled by default, macOS only, uses the system framework).
    public override IReadOnlyList<PluginReference> Plugins =>
    [
        new("UiInventorySample", true),
        new("UiConversationSample", true),
        new("RenderTrace", true),
        new("Foliage", true),
        new("ScreenCanvas", true),
        new("NvidiaDlss", true) { Platforms = [NativePlatform.Windows] },
        new("IntelXeSS", true) { Platforms = [NativePlatform.Windows] },
        new("AppleMetalFX", true) { Platforms = [NativePlatform.MacOS] }
    ];

    // The development shader provider starts ShaderCompileWorker (Docs/Design/ShaderSystem section 16.1 SSD19). Sandbox is a Game target, so the
    // worker is built before it with its own rules and output (Docs/Design/BuildTargets section 3.11); Sandbox finds it in the sibling output.
    // Release Sandbox has no provider and Android Sandbox does not start worker processes.
    public override IReadOnlyList<PrerequisiteTarget> PrerequisiteTargets =>
    [
        new("ShaderCompileWorker")
        {
            Platforms = [NativePlatform.Windows, NativePlatform.MacOS],
            Configurations = [NativeConfiguration.Debug, NativeConfiguration.Development]
        }
    ];
}
