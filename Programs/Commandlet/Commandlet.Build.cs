using Rocks.Build;
using Rocks.Build.Rules;

public sealed class CommandletHost : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "RocksCommandlet",
        ModuleDirectory = "Programs/Commandlet",
        Kind = NativeModuleKind.Executable,
        // Commandlet is a desktop tool. Android and iOS have no standard output backend, so only the common sources are listed (it is not
        // built unless a target includes it). The platform directory holds the standard output channel (StandardOutput.cpp).
        Sources = NativePlatforms.IsMobile(context.Platform)
            ? context.Sources("Programs/Commandlet/Private/Common")
            : context.Sources("Programs/Commandlet/Private/Common", $"Programs/Commandlet/Private/{context.PlatformDirectory}"),
        PrivateIncludeDirectories = [context.PathInRoot("Programs/Commandlet/Private/Common")],
        // TraceAnalysis (Developer): the trace-report command. Commandlet is a tool (Program) target, so it may link Developer modules.
        // Crypto: the log keygen/decode/seal commands (encrypted log files).
        // Compression: log decode/view read compressed log files (independent zstd frames per batch).
        // HostConfig: the config-dump command boots the same config context as the engine hosts (engine files, log.*, trace.*).
        // AssetRuntime: the content-sign command (signed cooked manifest envelope, Docs/Design/ContentSigning.ko.md).
        // ScriptModules: the script-module command and content-sign sign-module/verify-module (Docs/Design/SparksRelease.ko.md section 7).
        // AssetCommandlets (Developer): the asset-* commands (editor package index and AssetService, Docs/Design/AssetSystem
        // section 13 — the command functions live in that module so EngineTests can call them in process).
        // Animation, Texture: the asset type modules the asset commands start (Skeleton, AnimationClip; Texture2D and the other texture
        // classes — AssetRuntime is their dependency, Docs/Design/AssetSystem section 12.8).
        // Launch: the common entry point (command line capture, crash reporting and the tool log, Docs/Design/CrashHandlingAndLaunch.ko.md).
        // UnrealExchange (plugin enabled by the Commandlet target): the asset-import-unreal command (Docs/Design/UnrealExchange section
        // 10.5; a Program may depend on the modules of plugins its target enables, Docs/Design/BuildTargets BD39).
        // NodeGraphTools (Developer): the graph-dump, graph-validate and graph-diff commands (Docs/Design/NodeGraph section 9.4).
        // ShaderCompiler (Developer): the shader-compile command (Docs/Design/ShaderSystem section 11.1 SC13).
        // TextureTools (Developer): the texture importers, the settings normalization hook and the asset-import argument translator
        // (Docs/Design/AssetSystem section 12.12).
        // MeshTools and AnimationTools (Developer): the static mesh, skeletal mesh and animation clip cook processors (registered through
        // ProductCookProcessors) and the animation Build dependency hook (registered through ProductAssetHooks, Docs/Design/MeshAnimationAssets
        // section 13.1 item 1).
        // ProductCookProcessors (Developer): the product cook processor set shared with the editor asset source host; the command-line tool adds the
        // process-wide material shader bundle binding that the shader library cook stage reads (Docs/Design/RocksStrata section 39 STD212).
        // Collision: owns the Engine.json5 Collision section (Docs/Design/CollisionData.ko.md section 3); a program that reads the engine config
        // must register every section's settings struct (an unknown section is a config error), as Sandbox does.
        // Cooker module set (Docs/Design/BuildTargets section 3.10, BS10 item 1 and 4): the engine Runtime and ClientOnly modules that the engine
        // repository shipping target (Sandbox, Release) links, so their module lifetime objects register the same shader types in the cooker as in
        // the shipping executable (the shader library cook stage starts the engine group, policy check cooker-module-set). OpenGLGraphics is linked
        // on every platform: Windows shipping targets do not have it, but the rule is a superset and Android and macOS shipping targets do.
        // AudioAssets is an asset type module of asset commands and AudioTools registers the SoundClipImporter (Docs/Design/AudioSystem section
        // 3.36.3). SoundGraph is the SoundGraph asset type module and SoundGraphTools its cook processor (section 3.57.18). CurveAssets is an asset type module and CurveAssetTools registers the five curve asset importers and the curve table cook
        // processor (Docs/Design/CurveAssets sections 5.1 and 5.3); CurveAtlas is the color curve atlas texture class and CurveAtlasTools its type hooks
        // (bake on asset-set, asset-new and package open — section 4.3). LevelAssets is the level package asset type module and LevelAssetsEditor its type hooks and cook processor (Docs/Design/LevelPackage sections 2.4 and 4.1). Prefab is the prefab asset type module (its type hooks) and PrefabEditor its cook processor that rejects prefabs until the PF8 flattening (Docs/Design/Prefab section 11.4). Audio, AudioMiniaudio, AudioOpus and EngineAudio come from the Sandbox audio modes (sections 3.34.5, 3.35.11 and 3.37.1);
        // without the AudioOutputBackendRegistry and AudioDecoderRegistry host services their module lifetime objects stay idle in the cooker. WorldIntegration (with Mesh
        // and Material) comes from the Sandbox texture render cache (Docs/Design/RenderBase section 18.5 item 8).
        // SplashScreen comes from the Sandbox window mode (Docs/Design/SplashScreen); it registers no shader types and only shows a window when a
        // host calls SplashScreen::Show, which the cooker never does. UiCore, UiFramework and UiRender come from the Sandbox window UI panel
        // (Docs/Design/RenderBase section 18.5 item 9); UiRender's module lifetime object registers the UI shader types, so the engine cook carries them.
        // RendererShaders registers the renderer mesh pass shader types and the StaticMesh vertex input type (Docs/Design/Renderer section 21.2), so the
        // engine cook carries the engine mesh pass types and the material cook sees the material pass types.
        // Renderer joins the engine group like the Sandbox (Docs/Design/Renderer section 22.8); it registers shared constant slots only when the
        // host has an EngineShaderHost service, which the cooker does not.
        // Navigation (with Recast) comes from the Sandbox world navigation system (Docs/Design/Navigation section 4.6 NV2e); it registers no
        // shader types and builds navmeshes only in a game world.
        // TextLayoutBackend opens the faces of font files for the font importer of FontTools (Docs/Design/Font section 14.4).
        // LocalizationTools (Developer): the text-sync command (Docs/Design/Localization section 7.3 "LZ3h implementation rules").
        // ScriptLevelHooks (Developer): asset-cook --sparks-program registers the Sparks classes of the program once and offers the level
        // registry binder and the class key source to the level cook processor (Docs/Design/ScriptRuntime/38-EI6f3b.ko.md section 32.129
        // b2-D10).
        // Terrain is the terrain asset type module (TerrainLayerInfo — asset-new makes the hole layer engine content, Docs/Design/Terrain
        // section 2.6); it registers no shader types.
        // StaticLighting is the baked lighting data asset type module (LevelLightingData — Docs/Design/Ignis section 14.6); it registers
        // no shader types. StaticLightingCook (Developer) is its type hook and cook processor (section 14.6.9).
        // GameFeatures is the game feature data asset type module and GameFeaturesCook (Developer) its cook processor (Docs/Design/ModularGameplay
        // section 6.3); neither registers shader types.
        // Abilities is the ability effect asset type module and AbilitiesCook (Developer) its cook processor (Docs/Design/Abilities section 3.6). AbilityCues is the ability cue asset type module (section 8.4). AbilityFeatures has the game feature actions that game feature data holds (section 11.2.2).
        // GameplayInteractions brings the state tree, behavior tree, blackboard, environment query and smart object asset types. None registers
        // shader types.
        // TextCatalog comes from the Sandbox engine boot text service (Docs/Design/Localization section 8.3 "host wiring"); it registers no
        // shader types, and its module entry only registers the internationalization.culture user setting.
        // DialogueTools (Developer): the dialogue-script-export and dialogue-script-import commands (Docs/Design/AudioSystem section 3.59.5).
        // UiWidget, UiScreens and UiWorld come from the Sandbox game HUD (Docs/Design/UiToolkit/51-Ut5Completion/51.05-Ug1Design.ko.md section 51.5);
        // UiWidget is also an asset type module (WidgetAsset). UiSampleContent (Developer): the ui-sample-content command that writes the
        // Sandbox HUD widget asset and the ui-gallery-content command that writes the font sample of the UiDemo gallery (Docs/Design/Font
        // section 14.7) and the engine-font-content command that writes the default font assets of the engine (section 15.3). UiInventorySampleTools (plugin UiInventorySample enabled by the Commandlet target): the ui-inventory-content
        // command that writes the inventory sample screen (Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md section 53.7.5 item 6 c).
        // UiConversationSampleTools (plugin UiConversationSample): the ui-conversation-content command that writes the dialogue and chat samples
        // (53.09-Uh4Design.ko.md section 53.9.5 item 17).
        // UiWindowHost comes from the Sandbox --engine window accessibility (WindowAccessibility, 53.14-Uh9Design.ko.md); it registers no shader types.
        // GameFonts comes from the Sandbox game UI (the font service of the game, Docs/Design/Font section 15.6); it registers no shader types.
        // WorldStreaming and WorldSave come from the Sandbox game (Docs/Design/WorldStreaming section 4.1, Docs/Design/SaveGame.ko.md
        // section 7); they register no shader types.
        // ProceduralMesh, DynamicMeshFramework: levels that hold a ProceduralMeshComponent or a DynamicMeshComponent cook with its type
        // (Docs/Design/DynamicMesh chapters 4 and 6).
        // WorldText: levels that hold a TextRenderComponent cook with its type (Docs/Design/Font chapter 18); it registers no shader types.
        // GameplayAudio comes from the Sandbox game (Docs/Design/AudioSystem section 3.64); it registers no shader types.
        // AnimationDebug comes from the Sandbox game (Docs/Design/AnimationGraph section 20.5); it registers no shader types.
        // PlumeRender comes from the Sandbox game (Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md section 10.20.2); it registers no
        // shader types (the Plume vertex inputs are RendererShaders types).
        // NetCommandlets (Developer): the net-report and net-query commands (Docs/Design/GameNetworking section 10.10).
        // LevelMeshBatchingCommandlets (Developer): the level-mesh-batch command (Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md section 16.43.8).
        // PlumeCommandlets (Developer): the plume-refresh-static-values command (Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md
        // section 10.19.4.4).
        // MeshCommandlets (Developer): the asset-import-lod command (Docs/Design/MeshEditor/10-MX2dReimport.ko.md section 10.15).
        // PoseRetargetCommandlets (Developer): the clip-retarget command (Docs/Design/PoseRetarget/06-ClipTools.ko.md section 6.5).
        // PlantGraphExport (plugin PlantGraph enabled by the Commandlet target): the plant-export command (Docs/Design/Foliage section 19.7).
        // IgnisCommandlets (Developer): the bake-lighting command (Docs/Design/Ignis section 14.16.5). It starts IgnisWorker beside the tool.
        // Projects: the enabled plugins whose Config folders asset-cook --sparks-program reads (Docs/Design/ModularGameplay section 6.1).
        // AssetNugget: the shared shader folder that the host reads before any command opens a cache (Docs/Design/AssetSystem section 9.2.2).
        PublicDependencies = ["Core", "Launch", "Projects", "AssetNugget", "TraceAnalysis", "Crypto", "Compression", "HostConfig", "AssetRuntime", "AssetCommandlets", "Animation", "AnimationDebug",
            "Texture", "UnrealExchange", "UsdImporter", "GltfImporter", "NodeGraphTools", "ShaderCompiler", "TextureTools", "MeshTools", "AnimationTools", "Collision",
            "Engine", "Gameplay", "Physics", "Navigation", "EngineAssets", "PlatformWindow", "RenderBase", "RenderGraph", "ShaderCore", "D3D12Graphics", "D3D11Graphics", "MetalGraphics",
            "VulkanGraphics", "OpenGLGraphics", "Audio", "AudioMiniaudio", "AudioOpus", "EngineAudio", "VoiceChat", "GameplayAudio", "AudioAssets", "AudioTools", "DialogueTools", "SoundGraph", "SoundGraphTools", "CurveAssets", "CurveAssetTools", "CurveAtlas", "CurveAtlasTools", "FontTools", "TextLayoutBackend", "LevelAssets", "LevelAssetsEditor", "ScriptLevelHooks", "ScriptModules", "Prefab", "PrefabEditor", "ProceduralMesh", "DynamicMeshFramework", "Terrain", "StaticLighting", "StaticLightingWorld", "StaticLightingCook", "Abilities", "AbilitiesCook", "AbilityCues", "AbilityFeatures", "GameFeatures", "GameFeaturesCook", "GameplayInteractions", "ProductAssetHooks", "ProductAssetImporters", "ProductCookProcessors", "WorldIntegration", "WorldSave", "WorldStreaming", "WorldText", "Material", "MaterialCook",
            "SplashScreen", "UiCore", "UiFramework", "UiRender", "RendererShaders", "Renderer", "TextCatalog", "LocalizationTools", "UiWidget", "UiScreens", "UiWorld", "UiWindowHost", "GameFonts", "SubtitleUi", "UiSampleContent", "UiInventorySampleTools", "UiConversationSampleTools", "UiAssetTools", "NetCommandlets", "IgnisCommandlets", "LevelMeshBatchingCommandlets", "MeshCommandlets", "PlumeCommandlets", "PlumeRender", "PoseRetargetCommandlets", "PlantGraphExport"]
    };
}
