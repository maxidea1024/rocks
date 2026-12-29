using Rocks.Build;
using Rocks.Build.Rules;

// UI sample content tools (Docs/Design/UiToolkit/51-Ut5Completion/51.05-Ug1Design.ko.md section 51.5 "Sandbox HUD"): the ui-sample-content command of
// RocksCommandlet writes the Sandbox HUD widget asset through the asset service, and BuildSandboxHud builds its widget tree.
// The ui-gallery-content command writes the font sample of the UiDemo gallery (Docs/Design/Font section 14.7), and engine-font-content writes the
// default font assets of the engine (section 15.3).
// Developer module: the commandlet program and EngineTests link it, shipping runtime targets do not (UiWidget stays free of tools).
public sealed class UiSampleContent : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "UiSampleContent";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetCommandlets and AssetDatabase: SampleContentWriter.h (shared with sample plugins such as UiInventorySampleTools) exposes the asset
    // session. Core: the commandlet output and Result types in the public headers. UiWidget: ObjectRegistry and ObjectHandle of BuildSandboxHud.
    // UiScreens: the input device of the sample icon table (SandboxInputSample.h).
    // TextLayout: the hinting type of the engine font table (EngineFontContent.h).
    protected override string[] PublicDependencies => ["Core", "AssetCommandlets", "AssetDatabase", "TextLayout", "UiWidget", "UiScreens"];

    // AssetCommandlets: the asset session (OpenSession, write lock) and the shared command output helpers. AssetDatabase: the package set
    // (Create, MarkDirty, Save), logical paths, AssetService::Import for the icon textures and AssetService::Delete for --replace.
    // UiWorld: the HUD action bar and its button class. InputActions: the jump action and the HUD input context. UiRender and RasterCodec:
    // the icon SVGs drawn to PNG sources (Docs/Design/UiToolkit/51-Ut5Completion/51.07-Ug3Design.ko.md UG3c4b). Font: the gallery font and the
    // engine font. ToolFontSet: the faces, ranges and source files of the engine font.
    protected override string[] PrivateDependencies =>
        ["UiWorld", "InputActions", "UiRender", "RasterCodec", "Font", "ToolFontSet"];
}
