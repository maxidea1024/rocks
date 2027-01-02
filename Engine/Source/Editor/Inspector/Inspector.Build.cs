using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Rocks Strata Inspector (Docs/Design/RocksStrata section 29, UE PropertyEditor): turns the reflected fields of the selected objects into property grid
// rows (InspectorSource) and sends every edit through the editor commands (Docs/Design/RocksStrata section 18.6). Other editor modules register value
// editor and class layout customizations through its public headers. Loaded at run time by the RocksStrata host (StrataFeatureModules, DynamicModules).
public sealed class Inspector : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "Inspector";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // Public: the targets name a document and the field handle carries reflection values and paths; the source implements the property grid source;
    // the value editor registry hands factories the UI context (UiCore styles, UiFramework platform); the view shows a message text (Localization).
    protected override string[] PublicDependencies =>
        ["Core", "EditorBackend", "ObjectRuntime", "MetaSchema", "ToolElements", "UiFramework", "UiCore", "Localization"];

    // ModuleLoader: the module entry. Config: the Inspector user settings (read from and written to the user layer - section 31 STD137). EditorFramework and EditorShellApi: the shell panel extension and its context. CoreTypeBindings: the Core value type
    // mirrors (vector, rotator, quaternion and color editors are registered by type id). PlatformWindow: the value editor
    // clipboard. World: the panel self-test spawns an actor in its level. InspectorGallery: the gallery page objects (section 29 ST6e2 - its own
    // world and type registry). LevelAssets: the game type self-test reads a level body back in memory (section 30.4 9 ST7e2). Gameplay: the
    // default WorldSettings layout narrows the Director Override class choices to GameDirector (section 41.6 2 - UE DetailCustomizations uses Engine).
    // WorldIntegration: the default layouts order the categories of the mesh components (section 29 ST6d33).
    // AssetRuntime, TargetProfiles and Projects: per-platform value rows and the platform names of their add menu, listed from the engine
    // Config/TargetProfiles folder (section 29 ST6d8).
    protected override string[] PrivateDependencies =>
        ["ModuleLoader", "Config", "EditorFramework", "EditorShellApi", "CoreTypeBindings", "PlatformWindow", "World", "ObjectSerialization", "ReflectionText", "InspectorGallery", "LevelAssets", "Gameplay", "WorldIntegration", "AssetRuntime", "TargetProfiles", "Projects"];
}
