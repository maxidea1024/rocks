using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Rocks Strata settings screen (Docs/Design/RocksStrata section 31, UE Developer/SettingsEditor): lists the registered config settings structs as
// Editor Preferences and Project Settings sections, shows each section through the Inspector on a proxy object, and writes changed fields to the
// user or project config layer. Other editor modules override section categories and names through its public headers. Loaded at run time by the
// RocksStrata host (StrataFeatureModules, DynamicModules).
public sealed class SettingsEditor : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "SettingsEditor";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // Public: section overrides name settings struct types (MetaSchema TypeId) and carry Text names (Localization); the proxy object is a
    // reflected class (ObjectRuntime).
    protected override string[] PublicDependencies => ["Core", "MetaSchema", "ObjectRuntime", "Localization"];

    // ModuleLoader: the module entry. Config: the settings struct list, layer writes and sources. EditorBackend: the proxy edit document,
    // its history and commands. Inspector: the defaults hook and the property view. ReflectionText: proxy and config value export for comparison.
    // EditorFramework and EditorShellApi: the panels, Edit menu entries and panel context. UiFramework and UiCore: the category tree, labels
    // and panel text. PlatformWindow: the Inspector clipboard. ToolElements: the Reset to Defaults confirmation dialog. TextCatalog: the language
    // names of the editor and preview game language cells (Docs/Design/Localization section 8.4, LZ5e5b4).
    protected override string[] PrivateDependencies =>
        ["ModuleLoader", "Config", "EditorBackend", "Inspector", "ReflectionText", "EditorFramework", "EditorShellApi", "UiFramework", "UiCore",
         "PlatformWindow", "ToolElements", "TextCatalog"];
}
