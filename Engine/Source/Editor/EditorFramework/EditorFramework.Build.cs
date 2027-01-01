using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Rocks Strata shell (Docs/Design/RocksStrata sections 4 and 16): implements the EditorShell interface, assembles the main window, dock area,
// menus and panels over the window host, and runs the main loop. It creates the device through the graphics backend registry: the host loads the
// backend module it picked (section 16.12). Loaded at run time by the RocksStrata host (DynamicModules).
public sealed class EditorFramework : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorFramework";

    // The host loads it after the engine module group started (Docs/Design/RocksStrata section 6.3 step 4); the phase is checked against its
    // dependencies only (Docs/Design/ModuleLoader MD6).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // Public: PanelRegistry names dock and label element types and localized text descriptions; StrataStyle names style sets. ObjectRuntime: the
    // asset kind registry walks the base type chain to find the kind of an asset type (Docs/Design/RocksStrata section 33 STD147). UiFramework: the menu
    // registry entry descriptions carry menu actions and fills menu builders (section 25).
    // EditorBackend: ShellExtensions takes asset pre-save hooks (AssetPreSaveExtension) and owns their table (Docs/Design/MaterialEditor section 5.4).
    // Renderer: the shell scene rendering service and the editor view settings name ViewDesc, SceneFrameSettings and LaneSceneRenderer in public
    // headers, and the editor render lane processor opens the scene lane renderer next to the UI renderer (Docs/Design/RocksStrata section 37
    // STD190 and STD191). It is outside the host closure, so it starts on request when the host loads this module, before the shader registry freezes.
    // DesktopDialogs and Progress: the import file dialog and the import progress that the Asset Browser and the asset windows share name the
    // dialog filters and the progress task handles in public headers (Docs/Design/MeshEditor section 10.13).
    // Task: asset thumbnail jobs hand slow work to the thumbnail worker (section 52.4 item 7).
    protected override string[] PublicDependencies => ["EditorShellApi", "ToolElements", "Localization", "UiCore", "ObjectRuntime", "UiFramework", "EditorBackend", "Renderer", "DesktopDialogs", "Progress", "Task",
        "AssetRuntime"];

    // ProductAssetHooks and AssetRuntime (with the public EditorBackend): the shell opens the asset type session, product type hooks and the editor asset session
    // that panels read (section 22.4). ProductAssetImporters and TextureTools: the session's importer table and the single-source importer
    // translator (section 23 STD50 and STD51). LevelAssets: the shell registers the level opener for the level asset type (section 24).
    // Progress: the shell reads task progress snapshots for the status bar and failure notifications (section 28).
    // GameFeatures: the Tryout engine turns game features on and off (Docs/Design/ModularGameplay section 6.7).
    // Projects: the enabled plugins of the open project (Docs/Design/ModularGameplay section 6.1). Projects and DesktopDialogs: the recent project list, project switching and the Browse file dialog (section 30.4 item 8, ST7c).
    // SparksDictionaryExport, Tags and InputActions: the shell builds the tag and input action dictionaries from the Config sources and writes the
    // Sparks literal dictionary (section 34).
    // TextCatalog: the shell shows rejected translation files as notifications (Localization section 8.3, LZ3f2).
    // EditorAssetSourceHost: the shell runs the editor asset source for Tryout (Docs/Design/RocksStrata section 39.3 item 4, ES4a).
    // EngineAssets: the Tryout engine gets the EngineAssets subsystem when the editor asset source runs (section 39.3 item 4, ES4b).
    // WorldIntegration (with the public Task): the shell viewport scene parts make the asset loader workers, the texture and scene render caches and the render scene
    // connection that editor Worlds attach to through the outer subsystem table (Docs/Design/RocksStrata section 37.13 item 1).
    // SourceCodeAccess: the shell's source code service finds and starts the source code editor (Docs/Design/ScriptRuntime/36-EI6f4.ko.md
    // section 32.122 d1-D2).
    // ScriptGame and ScriptWorld: Tryout runs the project's Sparks program through the ScriptGame engine subsystem, and ScriptWorld offers the
    // script World service to the World catalog of the host closure (Docs/Design/ScriptRuntime/35-EI6f.ko.md section 32.93 f-D1).
    // ScriptDebug: the shell keeps the Sparks debugger channel open and Tryout binds its scripts to it (Docs/Design/SparksDebugger.ko.md
    // section 5.3). Rocks Strata has no Release configuration, so no Release executable links it.
    // SaveGame: Tryout stores saves in the project's Saved/SaveGames folder (Docs/Design/SaveGame.ko.md section 8.3).
    // WorldSave: Tryout worlds keep the state of levels and cells that leave and come back; the module offers its subsystem to the World
    // catalog (Docs/Design/SaveGame.ko.md section 7).
    // ScriptLevelHooks: the shell links the level editor program with the authoring index lookup (ScriptAssetIndexLookup). ScriptGame also gives
    // the registry binder that lets level and prefab copies make Sparks class objects (Docs/Design/ScriptRuntime/54-EI11.ko.md section 54.3).
    // RenderGraph: the texture preview draws one full screen pass for each preview (Docs/Design/TextureEditor.ko.md section 7.2).
    // Ignis and StaticLightingWorld: the shell installs the baked lighting validity check over the asset session's packages and updates the lighting
    // registry of the editing World and the Tryout Worlds (Docs/Design/Ignis section 14.9.10, IG4b3).
    // AssetNugget, AssetCooker (cook settings), TargetProfiles, MaterialCook and ShaderCore: the shell gives the lighting build the derived data cache, the target profile and
    // the shader formats (Docs/Design/Ignis section 14.16.7, IG7f).
    // RasterCodec and ContentHashing: the asset thumbnail service keeps thumbnails as PNG files named by content hash (Docs/Design/RocksStrata
    // section 52.4).
    // UiWorld: the Tryout game view routes its input through the game UI (Docs/Design/RocksStrata section 53.5).
    // ConsoleUi: the output log panel and the object that runs console lines (Docs/Design/GameConsole.ko.md section 2).
    protected override string[] PrivateDependencies =>
        [
            "EditorAssetSourceHost", "EngineAssets", "ToolFontSet", "UiWindowHost", "TextLayoutBackend", "RenderBase", "Graphics", "ModuleLoader", "AssetDatabase", "HostConfig",
            "ProductAssetHooks", "ProductAssetImporters", "TextureTools", "LevelAssets",
            "Projects", "SparksDictionaryExport", "Tags", "InputActions", "TextCatalog", "Gameplay", "GameFeatures", "ScriptDebug", "ScriptGame", "ScriptWorld", "ScriptLevelHooks", "SaveGame", "WorldSave",
            "SourceCodeAccess", "WorldIntegration", "UiWorld", "Ignis", "StaticLightingWorld", "RenderGraph",
            "AssetNugget", "AssetCooker", "TargetProfiles", "MaterialCook", "ShaderCore", "RasterCodec", "ContentHashing", "ConsoleUi",
        ];
}
