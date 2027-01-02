using Rocks.Build;
using Rocks.Build.Rules;
using static Rocks.Build.PackageText;

// Executable for checking the engine vertical path. Wires windows, input, the graphics devices (D3D12/D3D11/OpenGL/Vulkan), Engine and World.
// --self-test checks offscreen render results without a window. The sample renderer used for test drawing (SampleRenderer) lives in this
// executable (it is not the engine renderer).
// Shaders are Programs/Sandbox/Shaders mounted as /Plugin/Sandbox (ShaderSystem section 16.1 SSD19). They are not cooked: the executable puts its
// shader types and source folder into the engine shader host (RenderBase section 9.12) and, outside Release, links the DevelopmentShaderProvider
// module, whose module lifetime object attaches the development provider (Developer ShaderCompiler, the shader compile worker and the user tool
// store) that builds each device format's library in memory. Release Game targets must not reach Developer modules, so Release Sandbox has no
// provider and its drawing self-tests report NOT RUN.
// With an engine-only cook (asset-cook --engine --profile=<host>, Engine/Saved/Cooked/<profile>) the --engine run adds the EngineAssets
// subsystem and opens the cooked engine shader libraries instead (ShaderSystem section 16.1 SSD48); the --engine run registers only the engine
// module shader types so that its type set matches the cooker.
// Texture and WorldIntegration: the screen path converts cooked TexturePlatformData (engine procedural textures, memory scenes and the cooked
// test content of Programs/Sandbox/TestContent) into RenderBase cooked texture uploads with WorldIntegration PlatformTextureSource
// (Docs/Design/RenderBase section 18.5 items 7 and 8 — SM7, SM8).
// The OpenGL ES backend is the GLES31_PC preview on Windows and is kept out of Release Windows executables (ShaderSystem section 9, UE keeps the
// ES preview out of shipping Windows builds as well); Android always links it (GLES31_ANDROID).
// --audio-tone plays a test tone through Audio's output device; it links AudioMiniaudio, whose module lifetime object registers the
// miniaudio backend factory in the AudioOutputBackendRegistry host service (Docs/Design/AudioSystem section 3.34.5 — the host code never calls it).
// --microphone plays the default microphone back through the output device the same way (AudioCaptureBackendRegistry, section 3.57.45.7).
// --engine runs AudioEngineSubsystem and AudioWorldSubsystem from EngineAudio (keys 1-3 audio check, Docs/Design/AudioSystem section 3.35.11);
// The sky carrier demo builds its sounds with SoundGraphBuilder (SoundGraph, AudioAssets — Docs/Design/SkyCarrierDemo.ko.md).
// AudioOpus registers its decoder factory in the AudioDecoderRegistry host service for the engine decoder table (section 3.37.1).
// VoiceChat: the --engine host owns the VoiceCodecRegistry host service that AudioOpus fills with the voice codec (section 3.69.6).
// UiCore, UiFramework and UiRender: the --engine window draws a UI status panel over the scene on the same swap chain, and the window swap
// chain is a UI window surface (Docs/Design/RenderBase section 18.5 item 9); UiRender's module lifetime object registers the UI shader types.
// UiWidget is an asset type module (WidgetAsset, Docs/Design/UiToolkit section 5 and 51.5): the SandboxSource project asset session starts every
// module of AssetTypeModules, and the --engine game HUD reads widget assets (Docs/Design/UiToolkit/51-Ut5Completion/51.05-Ug1Design.ko.md section 51.5).
// GameFonts gives the game viewport UI its text in every build: it reads the engine font and the ICU data from the cooked engine content (Docs/
// Design/Font section 15.6), so a run without a cook has no text. UiInventorySample is the inventory sample screen that the HUD opens;
// UiConversationSample is the dialogue, chat and subtitle samples of --conversation (53.09-Uh4Design.ko.md section 53.9.5, UH4d).
// UiWorld hosts the game viewport UI (GameViewportUi, GameViewportUiSubsystem, PlayerScreenUi) that shows that HUD; UiScreens is the game
// screen stack the later UG stages add to the same viewport (section 51.2).
// RendererShaders registers the renderer mesh pass shader types and the StaticMesh vertex input type (Docs/Design/Renderer section 21.2); the
// Sandbox shader provider and its cooked engine library see the engine mesh pass types.
// Cloth: the renderer self-test scene W cloth runs compare the GPU cloth path with the CPU reference ApplyClothToRenderVertices
// (Docs/Design/Renderer section 38.5e, RS12e3).
// --editor-source=<project> opens the project asset session and the editor asset source host before the engine, so that EngineAssets reads
// packages that the source cooks on demand instead of a cook on disk (Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md section 39.3 item 3).
// The source loads the cook modules, which read EditorOnly data, so only the SandboxSource module (the same sources, built by the Program target
// SandboxSource with editor data — STD217) has it; the Game target Sandbox has no editor data and rejects the option.
// LevelAssets and Terrain: --level=<path> opens a cooked level package the way a game does (LevelPackageMap, Docs/Design/EngineRuntime section 40
// ERD230), and the levels saved from the showcases have terrains (Docs/Design/Terrain section 9.7.7). The game World takes its subsystems from the
// catalogs that the linked modules fill, so linking these modules is enough.
// WorldText: the levels of the game can hold a TextRenderComponent (Docs/Design/Font chapter 18); its subsystem comes from the World catalog.
// TerrainTools: the renderer self-test scene TW and the terrain showcases create terrains in a World (Docs/Design/Terrain sections 3.10.4 and
// 14.7); creating and merging a terrain needs editor data, so only SandboxSource has it. AssetDatabase and LevelAssetsEditor save such a scene as a
// level package (--save-level=<path>).
// PinnedWarp: the self-test and --graphics=d3d12-warp use the pinned software Direct3D device instead of the one of Windows (Docs/Design/
// PinnedWarp.ko.md).
// ProceduralMesh, DynamicMesh and DynamicMeshFramework: scene PM draws ProceduralMeshComponent and DynamicMeshComponent through the same frame
// (Docs/Design/DynamicMesh sections 4.4 and 6.6).
// EnginePlume and PlumeRender: the levels of the Plume scene hold effect components, and the game World draws them (Docs/Design/Plume/
// 10-Renderers/10.20-Pu6eSandboxScene.ko.md section 10.20.2). The modules offer their World subsystems at module start, and the product
// registries already register the Plume asset hooks and cook processors for the source, so linking is enough.
// PlumeTools: the plume-sprites showcase assembles its effect systems with the Plume graph and asset assembly API and saves them before the
// level (section 10.20.3); assembling reads EditorOnly graphs, so only SandboxSource has it.
public sealed class SandboxProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context)
    {
        return Create(context, sourceTarget: false);
    }

    /// <summary>
    /// Builds the Sandbox executable module rule: <c>Sandbox</c> for the Game target when sourceTarget is false, otherwise <c>SandboxSource</c>
    /// for the editor data Program target (the same sources with <c>--editor-source</c>, Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md STD217).
    /// </summary>
    public static NativeModuleInput Create(BuildContext context, bool sourceTarget)
    {
        bool release = context.Configuration == NativeConfiguration.Release;
        // iOS cannot start the shader compile worker (no child processes), so the app opens host-cooked engine shaders only
        // (Docs/Design/IosPlatform.ko.md ND10).
        bool shaderProvider = !release && context.Platform != NativePlatform.IOS;
        bool openGl = context.Platform != NativePlatform.Windows || !release;
        // The self-test reads the trace file of --trace-file with TraceAnalysis (Developer) outside Release only.
        bool traceAnalysis = !release;
        // --export-sparks-dictionary writes the Sparks literal dictionary with SparksDictionaryExport (Developer) outside Release only
        // (Docs/Design/ScriptRuntime/24-EI5h.ko.md section 28.6 h2-D4).
        bool sparksDictionaryExport = !release;
        // The Polyte culling self-test builds its own meshes with PolyteBuild (Developer), so it runs outside Release only
        // (Docs/Design/Polyte section 7.2).
        bool polyteBuild = !release;
        // WARP devices use the pinned version of PinnedWarp (Developer, Windows) outside Release only (Docs/Design/PinnedWarp.ko.md section 4).
        bool pinnedWarp = !release && context.Platform == NativePlatform.Windows;
        // The window text input self-test sends input method text to a hidden window with PlatformWindowTestFixtures. That module is test-only,
        // so a Game target cannot reach it (Docs/Design/BuildTargets section 3.3 BD62): only the SandboxSource module has the self-test, on the
        // desktop platforms outside Release (Docs/Design/UiToolkit section 19.2).
        bool windowTestFixtures = sourceTarget && !release &&
            (context.Platform == NativePlatform.Windows || context.Platform == NativePlatform.MacOS);
        // --editor-source=<project> reads assets from the editor asset source (EditorAssetSourceHost, Developer). Only the SandboxSource
        // module on the desktop platforms outside Release has it; the source cooks with the shader provider (Docs/Design/RocksStrata/
        // 39-EditorAssetSourceHost.ko.md section 39.3 item 3 — ES3).
        bool editorSource = sourceTarget && shaderProvider &&
            (context.Platform == NativePlatform.Windows || context.Platform == NativePlatform.MacOS);
        // The self-test closes the native D3D12 queue (D3D12QueueGate) in Private/Win64 on Windows; Private/Generic replaces it elsewhere.
        string platformFolder = context.Platform == NativePlatform.Windows ? "Win64" : "Generic";
        string[] platformFolders = ["Win64", "Generic"];
        // Name under the app icon (Docs/Design/Localization section 6.6).
        PackageText appName = Loc("Sandbox.AppName", "Rocks Sandbox", note: "Application name under the home screen icon.");
        return new()
        {
            Name = sourceTarget ? "SandboxSource" : "Sandbox",
            // Both modules compile the same Shaders folder, whose files include /Engine/Generated/Sandbox/<struct>.rsh.
            ShaderParameterModule = "Sandbox",
            ModuleDirectory = "Programs/Sandbox",
            Kind = NativeModuleKind.Executable,
            // Android builds Sandbox as an APK program (lib Sandbox .so loaded by NativeActivity — Docs/Design/AndroidPlatform.ko.md).
            AndroidPackage = !sourceTarget && context.Platform == NativePlatform.Android
                ? new AndroidPackage("com.rocks.sandbox", context.PathInRoot("Programs/Sandbox/AndroidAssets"), Microphone: true, DisplayName: appName)
                : null,
            // iOS builds Sandbox as an app bundle (Sandbox.app — Docs/Design/IosPlatform.ko.md section 9).
            // --microphone asks for the microphone, so both packages opt in (Docs/Design/AudioSystem section 3.57.45.7).
            IosPackage = !sourceTarget && context.Platform == NativePlatform.IOS
                ? new IosPackage("com.rocks.sandbox", EngineContent: true,
                    MicrophoneUsageDescription: Loc("Sandbox.MicrophoneUsage",
                        "Sandbox plays the microphone back through the output device to check audio capture.",
                        note: "Reason shown in the iOS microphone permission dialog."),
                    DisplayName: appName)
                : null,
            // EditorSource holds the source mode implementation (SandboxEditorSource), which includes the EditorAssetSourceHost headers, and
            // WindowTests the self-test that includes the PlatformWindowTestFixtures headers; only the module that depends on them compiles the
            // folders.
            Sources = context.Sources(["Programs/Sandbox/Private",
                .. (editorSource ? ["Programs/Sandbox/EditorSource"] : Array.Empty<string>()),
                .. (windowTestFixtures ? ["Programs/Sandbox/WindowTests"] : Array.Empty<string>())])
                .Where(source => platformFolders.All(folder => folder == platformFolder ||
                    !source.Replace('\\', '/').Contains($"/Programs/Sandbox/Private/{folder}/", StringComparison.Ordinal)))
                .ToArray(),
            // The engine shader probe ids are shared by the probe shaders and the self-test (Docs/Design/EngineShaders section 7.6). Layouts shared
            // by C++ and HLSL are included as <Shared/LayeredSurfaceLayout.h> (Docs/Design/LayeredSurface section 8.2).
            PrivateIncludeDirectories = [context.PathInRoot("Programs/Sandbox/Private"), context.PathInRoot("Programs/Sandbox/EngineShaderTests/Shared"), context.PathInRoot("Engine/Shaders")],
            PrivateDefines = [$"SANDBOX_OPENGL={(openGl ? 1 : 0)}",
                $"SANDBOX_TRACE_ANALYSIS={(traceAnalysis ? 1 : 0)}",
                $"SANDBOX_SPARKS_DICTIONARY_EXPORT={(sparksDictionaryExport ? 1 : 0)}",
                $"SANDBOX_POLYTE_BUILD={(polyteBuild ? 1 : 0)}",
                $"SANDBOX_PINNED_WARP={(pinnedWarp ? 1 : 0)}",
                $"SANDBOX_WINDOW_TEST_FIXTURES={(windowTestFixtures ? 1 : 0)}",
                $"SANDBOX_EDITOR_SOURCE={(editorSource ? 1 : 0)}"],
            PublicDependencies = ["Launch", "Localization", "TextCatalog", "Engine", "EngineAssets", "Texture", "TextureStreaming", "WorldIntegration", "AnimationDebug", "WorldSave", "WorldStreaming", "WorldText", "Collision", "Physics", "Cloth", "Navigation", "Gameplay", "Hlod", "HostConfig", "PlatformWindow", "SplashScreen", "RenderBase", "RenderGraph", "ShaderCore", "UiCore", "UiFramework", "UiRender", "UiWidget", "UiScreens", "UiWorld", "SubtitleUi", "UiWindowHost", "WebBrowser", "UiWebBrowser", "WebBrowserChromium", "GameFonts", "UiInventorySample", "UiConversationSample", "ScreenCanvas", "InputActions", "LevelAssets", "Terrain", "RendererShaders", "Renderer", "StaticLighting", "D3D12Graphics",
                "D3D11Graphics", "VulkanGraphics", "MetalGraphics", "Audio", "AudioMiniaudio", "AudioOpus", "AudioAssets", "SoundGraph", "EngineAudio", "VoiceChat", "GameplayAudio", "RasterCodec",
                "EnginePlume", "PlumeRender",
                .. (openGl ? ["OpenGLGraphics"] : Array.Empty<string>()),
                .. (shaderProvider ? ["DevelopmentShaderProvider"] : Array.Empty<string>()),
                .. (traceAnalysis ? ["TraceAnalysis"] : Array.Empty<string>()),
                .. (sparksDictionaryExport ? ["SparksDictionaryExport"] : Array.Empty<string>()),
                .. (polyteBuild ? ["PolyteBuild"] : Array.Empty<string>()),
                .. (pinnedWarp ? ["PinnedWarp"] : Array.Empty<string>()),
                .. (windowTestFixtures ? ["PlatformWindowTestFixtures"] : Array.Empty<string>()),
                .. (editorSource ? ["AssetDatabase", "ContentHashing", "DynamicMesh", "DynamicMeshFramework", "EditorAssetSourceHost", "LevelAssetsEditor", "Material", "PlumeTools", "ProceduralMesh", "TerrainTools", "World"] : Array.Empty<string>())]
        };
    }
}
