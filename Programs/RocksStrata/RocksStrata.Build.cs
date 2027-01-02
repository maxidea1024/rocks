using Rocks.Build;
using Rocks.Build.Rules;

// Rocks Strata host executable (Docs/Design/RocksStrata sections 6 and 16). It only owns the boot order: command line, splash, the engine shader
// host, loading the shell module EditorFramework (DynamicModules - reached through the header-only EditorShellApi), and shutdown. Outside Release it
// carries the development shader provider (like UiDemo); Rocks Strata has no Release configuration.
public sealed class RocksStrataProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context)
    {
        bool shaderProvider = context.Configuration != NativeConfiguration.Release;
        return new()
        {
            Name = "RocksStrata",
            ModuleDirectory = "Programs/RocksStrata",
            Kind = NativeModuleKind.Executable,
            Sources = context.Sources("Programs/RocksStrata/Private"),
            PublicDependencies = ["Launch", "Localization", "TextCatalog", "EditorShellApi", "UiWindowHost", "ModuleLoader", "Graphics", "SplashScreen", "HostConfig", "Progress",
                "LocalizationTools", "ObjectRuntime", .. (shaderProvider ? ["DevelopmentShaderProvider"] : Array.Empty<string>())],
            // Progress: the host starts the progress hub before the splash and stops it after the shell (section 28 STD98).
            // LocalizationTools and ObjectRuntime: the command mode `--run=text-sync` starts every reflection module with a type registrar attached
            // and runs the text-sync command (section 40.14 TS1).
            // Graphics backends are picked at run time through the backend registry (Docs/Design/RocksStrata section 16.12, --graphics=).
            // Feature modules register their panels as shell extensions (section 22, StrataFeatureModules in Main.cpp).
            // The engine runtime reflection modules after MetalGraphics are carried like UE's editor carries the engine runtime modules: the host
            // starts them after the shell and before the feature modules (StrataRuntimeModules in StrataModules.cpp), and the command mode registers their
            // types (section 40.14 item 7). TerrainMaterial (Developer) registers the terrain material nodes the same way (Docs/Design/Terrain 14.6.3).
            DynamicModules = ["EditorFramework", "EditorViewport", "AssetBrowser", "LevelEditor", "Inspector", "SettingsEditor", "GraphView", "VirtualTextureEditor", "TerrainEditor", "EditorMaterial", "SkeletonView", "EditorMesh", "EditorTexture", "EditorFont", "EditorTextureGraph", "EditorAudio", "EditorThumbnails", "EditorProceduralMesh", "EditorAnimation", "TranslationEditor", "EditorInputActions", "LevelMeshBatchingEditor", "EditorCurves", "D3D11Graphics", "D3D12Graphics", "VulkanGraphics", "MetalGraphics",
                "Abilities", "AbilityCues", "AbilityFeatures", "Ai", "AnimationDebug", "DynamicMeshFramework", "EngineAudio", "EnginePlume", "GameConsole", "GameFeatures", "GameplayAudio", "GameplayDebugger", "GameplayInteractions", "GameplayStateTree", "Hlod", "ModularGameplay", "NetGame", "Plume", "PlumeRender", "PlumeSchema", "ProceduralMesh", "SaveGame", "ScriptRuntime", "ScriptWorld", "SmartObjects", "StateTree", "StaticLighting", "StaticLightingWorld", "SubtitleUi", "Terrain", "TerrainMaterial", "UiBudgetModels", "UiScreens", "UiWidget", "UiWorld", "WorldConditions", "WorldIntegration", "WorldStreaming", "WorldText"]
        };
    }
}
