using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Texture editor (Docs/Design/TextureEditor.ko.md): registers the five texture asset kinds and one texture asset editor (a window with a
// dock area of the texture viewport and a Details tab on the shell asset editor host). Loaded at run time by the RocksStrata host
// (StrataFeatureModules, DynamicModules) after EditorMesh.
public sealed class EditorTexture : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorTexture";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell extensions and fails without the shell.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // ObjectRuntime, MetaSchema and CoreTypeBindings: the texture editor user settings (their generated Settings reflection).
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "MetaSchema", "CoreTypeBindings"];

    // ModuleLoader and EditorShellApi: the module entry and finding the shell. EditorFramework: the shell extensions, the menus and commands, and
    // the texture preview service. Config: the user settings. Inspector: the Texture Info rows of the details. EditorBackend and AssetDatabase:
    // the asset document and the saved state of its package. Texture, WorldIntegration, RenderBase and GraphicsTypes: the texture type, its
    // render information, the inspector channels and the pixel formats. ToolElements, UiFramework, UiCore, TextLayout and Input: the window
    // content. PlatformWindow: the number box clipboard. PlatformBase: the self-test wait limit and the
    // exported files. RasterCodec and ImageCodec: the image files of render targets. TextureTools: the size
    // limit of the texture build. SettingsEditor: opening the settings of the texture editor.
    // Localization: the text.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "EditorShellApi", "EditorFramework", "Config", "Inspector", "EditorBackend", "AssetDatabase", "Texture", "WorldIntegration",
        "RenderBase", "GraphicsTypes", "ToolElements", "UiFramework", "UiCore", "TextLayout", "Input", "PlatformWindow", "PlatformBase",
        "RasterCodec", "ImageCodec", "TextureTools", "SettingsEditor", "Localization"
    ];
}
