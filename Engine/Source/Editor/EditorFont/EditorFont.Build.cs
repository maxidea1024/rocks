using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Font editor (Docs/Design/Font chapter 17): registers the Font and FontFace asset kinds and the font and font face asset editors (windows
// with a dock area of tabs on the shell asset editor host). Loaded at run time by the RocksStrata host (StrataFeatureModules,
// DynamicModules) after EditorTexture.
public sealed class EditorFont : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorFont";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell extensions and fails without the shell.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // ObjectRuntime, MetaSchema and CoreTypeBindings: the font editor user settings (their generated Settings reflection). Font: the bake
    // settings object holds the import options of prebaked fonts.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "MetaSchema", "CoreTypeBindings", "Font"];

    // ModuleLoader and EditorShellApi: the module entry and finding the shell. EditorFramework: the shell extensions, the menus and commands,
    // and the file dialogs. Inspector: the details rows and the asset boxes of the typeface entries. EditorBackend and AssetDatabase: the
    // asset document and the font file in its package. AssetRuntime: the package bulk store. TextLayout and TextLayoutBackend: the font face
    // description and the inspection of the font file. FontTools: the importer of the font files that the Font window
    // adds. Texture, ImageCodec and RasterCodec: the pages of prebaked fonts and their image files. Config: the preview colors in the user
    // settings. UiWindowHost: the shell text renderer that draws the preview. ToolElements, UiFramework and UiCore: the window content.
    // PlatformWindow: the text box clipboard. PlatformBase: the exported file. Localization: the text. ReflectionText: the bake settings as
    // import options. Task: the worker that draws the thumbnails. WorldText: the details of the text render component.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "EditorShellApi", "EditorFramework", "Inspector", "EditorBackend", "AssetDatabase", "AssetRuntime",
        "FontTools", "Texture", "ImageCodec", "RasterCodec", "Config", "TextLayout", "TextLayoutBackend", "UiWindowHost", "ToolElements",
        "UiFramework", "UiCore", "PlatformWindow", "PlatformBase", "Localization", "ReflectionText", "Task", "WorldText"
    ];
}
