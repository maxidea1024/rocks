using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Rocks Strata Asset Browser (Docs/Design/RocksStrata section 22): a feature module that registers the Asset Browser panel as a shell extension
// in Startup and releases it in Shutdown (STD46). The panel shows the folders and assets of the shell asset session (tiles, list, search, type filters, history). Loaded at run time by the
// RocksStrata host (StrataFeatureModules, DynamicModules).
public sealed class AssetBrowser : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "AssetBrowser";

    // Loaded after the shell module, like EditorFramework (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // Public: the panel id constant and the user settings (ObjectRuntime and MetaSchema: their generated Settings reflection).
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "MetaSchema"];

    // EditorFramework: shell extensions, panel context and asset events. EditorBackend and AssetDatabase: the editor asset session and its index.
    // UiFramework, UiCore and ToolElements: the folder tree, asset views, rows and path bar. PlatformWindow: the search box clipboard.
    // Config: the user settings. ModuleLoader: the start context. Localization: the panel text.
    // DesktopDialogs: the OS file open dialog for Import and Reimport with New File. Progress: the import progress window.
    // LevelAssets: the level asset type that Advanced Copy leaves out (Docs/Design/RocksStrata section 36.3 item 23).
    protected override string[] PrivateDependencies =>
        ["EditorFramework", "EditorShellApi", "EditorBackend", "AssetDatabase", "UiFramework", "UiCore", "ModuleLoader", "Config", "Localization", "Progress",
         "ToolElements", "PlatformWindow", "DesktopDialogs", "LevelAssets"];
}
