using Rocks.Build;
using Rocks.Build.Rules;
using static Rocks.Build.PackageText;

// Standalone example that wires input, the UI runtime and Graphics into a window (Docs/Design/UiToolkit section 9.1). The UI shaders are engine
// shader types (UiRender UiShaderTypes); outside Release the demo carries the development shader provider (Developer DevelopmentShaderProvider)
// that builds the device format's library in memory, like Sandbox (ShaderSystem section 16.1 SSD19). Without the provider (Release, and iOS
// where the worker cannot start - Docs/Design/IosPlatform.ko.md ND10) the demo opens the engine cook's shader libraries (asset-cook --engine,
// Engine/Saved/Cooked/<profile>); the iOS app bundle carries that cook. A cooked library opens only for the same shader type set as the
// cooking commandlet, so every configuration links RendererShaders (the renderer mesh pass types) next to RenderBase and UiRender: the
// gallery content cook (Programs/UiDemo/GalleryContent) carries UI material shaders in its project set (Docs/Design/UiToolkit section 41.15).
// Engine, Material and EngineAssets read the gallery materials from that cook.
public sealed class UiDemoProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context)
    {
        bool shaderProvider = context.Configuration != NativeConfiguration.Release && context.Platform != NativePlatform.IOS;
        // --graphics= picks the device backend (Docs/Design/UiToolkit section 45.7 SH-F4d). OpenGL is linked outside Windows Release, like Sandbox.
        bool openGl = context.Platform != NativePlatform.Windows || context.Configuration != NativeConfiguration.Release;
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
                    "Engine/Source/ThirdParty/TestFontDroidSansFallback",
                    "Engine/Source/ThirdParty/TestFontGenerated", "Engine/Source/ThirdParty/TestFontNanumGothic",
                    "Engine/Source/ThirdParty/TestFontNotoNaskhArabic", "Programs/UiDemo/Content"
                ], DisplayName: Loc("UiDemo.AppName", "Rocks UI Demo", note: "Application name under the home screen icon."))
                : null,
            Sources = context.Sources("Programs/UiDemo/Private"),
            PublicDependencies = ["Launch", "Localization", "TextCatalog", "PlatformWindow", "D3D11Graphics", "D3D12Graphics", "VulkanGraphics", "MetalGraphics", "GraphicsTypes", "UiFramework", "ConsoleUi", "ToolElements", "ToolFontSet", "UiWindowHost", "UiRender", "UiWidget", "RenderBase", "ShaderCore", "ModuleLoader",
                .. (shaderProvider ? ["DevelopmentShaderProvider"] : Array.Empty<string>()),
                .. (openGl ? ["OpenGLGraphics"] : Array.Empty<string>())],
            PrivateDefines = [$"UIDEMO_COOKED_SHADERS={(shaderProvider ? 0 : 1)}", $"UIDEMO_OPENGL={(openGl ? 1 : 0)}"],
            PrivateDependencies = ["EngineAssets", "Engine", "Material", "AssetRuntime", "RendererShaders", "AssetDatabase", "UiScreens", "UiWorld", "SubtitleUi", "AudioAssets", "UiInventorySample", "TextLayoutBackend", "HostConfig", "Config", "UiRemoteImage", "RasterCodec", "WebBrowser", "UiWebBrowser", "WebBrowserChromium",
                // UiInventorySample: the pixel check scene Inventory shows the sample's screen from the TestContent cook
                // (Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md section 53.7.5, UH3e4).
                // --budget opens a trace session and reads its file back (Docs/Design/UiToolkit section 50.2), like Sandbox and Commandlet;
                // UiBudgetAnalysis turns the render lane CPU scopes and the GPU scopes into per-frame budget samples.
                // UiBudgetModels: the view models the Widget version scenes bind to (51-Ut5Completion/51.10-Ug6Design.ko.md UG6c).
                "TraceCapture", "TraceAnalysis", "UiBudgetAnalysis", "UiBudgetModels",
                // --accessibility-check reads and presses the gallery window like a screen reader (Docs/Design/UiToolkit section 53.14.7).
                "PlatformWindowTestFixtures"]
        };
    }
}
