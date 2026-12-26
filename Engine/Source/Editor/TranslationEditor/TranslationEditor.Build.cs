using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Rocks Strata translation panel (Docs/Design/Localization section 7.10, LZ18b; UE LocalizationDashboard and TranslationEditor): lists every
// source text with its translation state for one language, edits and checks a translation, and accepts it into the translation file. Loaded at
// run time by the RocksStrata host (StrataFeatureModules, DynamicModules).
public sealed class TranslationEditor : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "TranslationEditor";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // The module has no public headers yet; Core is every module's base.
    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader: the module entry. LocalizationTools: the work model that reads, checks and writes the translation files. Localization and
    // TextCatalog: culture tags, the display order of names, the inspection the rows come from and the language names. Projects: the engine
    // directory. EditorBackend and AssetDatabase: the directory of the open project. EditorFramework and EditorShellApi: the panel, the Tools
    // menu entry, the unsaved work question and the panel context. ToolElements: the search expression, buttons and the tool bar parts.
    // UiFramework and UiCore: the list, splitter and labels. PlatformWindow: the clipboard of the text boxes. RasterCodec and ContentHashing: the
    // PNG files of the screens where a text was picked (LZ18d).
    protected override string[] PrivateDependencies =>
        ["ModuleLoader", "LocalizationTools", "Localization", "TextCatalog", "Projects", "EditorBackend", "AssetDatabase",
         "EditorFramework", "EditorShellApi", "ToolElements", "UiFramework", "UiCore", "PlatformWindow", "RasterCodec", "ContentHashing"];
}
