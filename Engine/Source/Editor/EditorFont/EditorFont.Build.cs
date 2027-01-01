using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Font editor (Docs/Design/Font chapter 17): registers the Font and FontFace asset kinds and the font face asset editor (a window with a dock
// area of a Details tab and a Preview tab on the shell asset editor host). Loaded at run time by the RocksStrata host (StrataFeatureModules,
// DynamicModules) after EditorTexture.
public sealed class EditorFont : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorFont";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell extensions and fails without the shell.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader and EditorShellApi: the module entry and finding the shell. EditorFramework: the shell extensions, the menus and commands,
    // and the export file dialog. Inspector: the source file and face rows of the details. EditorBackend and AssetDatabase: the asset document
    // and the font file in its package. AssetRuntime and ObjectRuntime: the package bulk store and the open object. Font, TextLayout and
    // TextLayoutBackend: the asset types, the font face description and the inspection of the font file. UiWindowHost: the shell text renderer
    // that draws the preview. ToolElements, UiFramework and UiCore: the window content. PlatformWindow: the text box clipboard. PlatformBase:
    // the exported file. Localization: the text.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "EditorShellApi", "EditorFramework", "Inspector", "EditorBackend", "AssetDatabase", "AssetRuntime", "ObjectRuntime",
        "MetaSchema", "Font", "TextLayout", "TextLayoutBackend", "UiWindowHost", "ToolElements", "UiFramework", "UiCore", "PlatformWindow",
        "PlatformBase", "Localization"
    ];
}
