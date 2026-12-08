using Rocks.Build;
using Rocks.Build.Rules;

// Standalone example that wires input, the UI runtime and Graphics into a window (Docs/Design/UiToolkit section 9.1). The UI shaders are engine
// shader types (UiRender UiShaderTypes); the demo has no cooked shader library, so outside Release it carries the development shader provider
// (Developer DevelopmentShaderProvider) that builds the device format's library in memory, like Sandbox (ShaderSystem section 16.1 SSD19).
// Without the provider (Release, and iOS where the worker cannot start - Docs/Design/IosPlatform.ko.md ND10) the demo opens the engine cook's
// shader libraries (asset-cook --engine, Engine/Saved/Cooked/<profile>); the iOS app bundle carries that cook. The engine cook holds the shader
// types of the engine release target (Sandbox — Docs/Design/BuildTargets section 3.10) and a library opens only for the same type set, so that
// build also links RendererShaders (the renderer mesh pass types) next to RenderBase and UiRender.
public sealed class UiDemoProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context)
    {
        bool shaderProvider = context.Configuration != NativeConfiguration.Release && context.Platform != NativePlatform.IOS;
        return new()
        {
            Name = "UiDemo",
            ModuleDirectory = "Programs/UiDemo",
            Kind = NativeModuleKind.Executable,
            // The bundle mirrors the repository root: the tool fonts and ICU data (ToolFontSet) and the demo content are read relative to the
            // engine directory (Docs/Design/IosPlatform.ko.md section 9).
            IosPackage = context.Platform == NativePlatform.IOS
                ? new IosPackage("com.rocks.uidemo", EngineContent: true, RepositoryDirectories:
                [
                    "Engine/Content/Ui", "Engine/Source/ThirdParty/IcuData", "Engine/Source/ThirdParty/TestFontRoboto", "Engine/Source/ThirdParty/TestFontDroidSansMono",
                    "Engine/Source/ThirdParty/TestFontGenerated", "Engine/Source/ThirdParty/TestFontNanumGothic",
                    "Engine/Source/ThirdParty/TestFontNotoNaskhArabic", "Programs/UiDemo/Content"
                ])
                : null,
            Sources = context.Sources("Programs/UiDemo/Private"),
            PublicDependencies = ["Launch", "Localization", "PlatformWindow", "D3D11Graphics", "MetalGraphics", "UiFramework", "ToolElements", "ToolFontSet", "UiWindowHost", "UiRender", "UiWidget", "RenderBase", "ShaderCore", "ModuleLoader",
                .. (shaderProvider ? ["DevelopmentShaderProvider"] : Array.Empty<string>())],
            PrivateDefines = [$"UIDEMO_COOKED_SHADERS={(shaderProvider ? 0 : 1)}"],
            PrivateDependencies = ["EngineAssets", .. (shaderProvider ? Array.Empty<string>() : ["RendererShaders"]), "AssetDatabase", "UiScreens", "UiWorld", "TextLayoutBackend", "HostConfig", "Config", "UiRemoteImage"]
        };
    }
}
