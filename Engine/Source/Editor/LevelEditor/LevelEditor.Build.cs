using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Rocks Strata level editor (Docs/Design/RocksStrata section 24): a feature module that registers the Outliner panel as a shell extension in Startup
// and releases it in Shutdown (STD63). The Outliner shows the actors of the level open in the shell level session as a tree (search, sort, footer).
// Loaded at run time by the RocksStrata host (StrataFeatureModules, DynamicModules).
public sealed class LevelEditor : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "LevelEditor";

    // Loaded after the shell module, like EditorFramework (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // Public: the panel id constant and the placement user settings (ObjectRuntime and MetaSchema: their generated Settings reflection).
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "MetaSchema"];

    // EditorFramework and EditorShellApi: shell extensions and the panel context. EditorBackend and World: the level session, its world and documents.
    // UiFramework, UiCore and ToolElements: the search box, header row, tree and rows. PlatformWindow: the search box clipboard.
    // ObjectRuntime and MetaSchema (public): actor type names. ModuleLoader: the start context. Localization: the panel text.
    // Config: the placement user settings (registered by the module and written to the user layer - section 36.3 item 15).
    // ReflectionText: the value walk that collects the asset references of the selected actors (Asset Options - section 36.3 item 20).
    // Gameplay: the GameDirector type that roots the World Override Director list (section 41.6 item 1).
    // LevelAssets and SettingsEditor: the project default Director (MapsSettings) and its project layer write (section 41.6 item 3).
    // EditorViewport and RenderData: the level viewport panel (viewport element, its commands and the scene view it fills - section 37.12).
    // PlatformWindow also answers the remote session check for the initial Realtime value (section 37.12 item 7).
    // WorldIntegration: viewport picking maps render instance ids to components and the selection outline marks components (section 42.9 items 4-5).
    // UiWorld: the debug text element drawn over the level viewport (section 37.19).
    // SparksTools: the level script commands find script files and check new ones (Docs/Design/LevelScript section 11.10 LS4c4).
    // EngineAssets: the build-navigation command waits until the meshes of a level are loaded (Docs/Design/Navigation section 14.12).
    // AssetRuntime and Mesh: vertex snapping reads the mesh vertices of the level (section 42.11 item 6).
    protected override string[] PrivateDependencies =>
        ["EditorFramework", "EditorShellApi", "EditorBackend", "World", "UiFramework", "UiCore", "ModuleLoader", "Localization", "ToolElements",
         "PlatformWindow", "Config", "ReflectionText", "Gameplay", "LevelAssets", "SettingsEditor", "EditorViewport", "RenderData", "ObjectSerialization",
         "Renderer", "WorldIntegration", "UiWorld", "SparksTools", "EngineAssets", "AssetRuntime", "Mesh"];
}
