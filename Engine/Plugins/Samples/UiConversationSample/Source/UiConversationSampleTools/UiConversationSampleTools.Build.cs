using Rocks.Build.Rules;

// UI conversation sample content tools (Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md section 53.9.5 item 17, stage UH4d): the
// ui-conversation-content command of RocksCommandlet writes the continue action, its input context, the text styles, the sample script and the
// four widget assets with fixed ids. Developer module of the UiConversationSample plugin, only in targets with editor data (it links the asset
// database): Commandlet and EngineTests link it, game targets such as Sandbox link only the Runtime module.
public sealed class UiConversationSampleTools : PluginModuleRules
{
    protected override string ModuleName => "UiConversationSampleTools";

    // Core: the commandlet output and Result types in the public headers. ObjectRuntime: AssetId and object handles.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime"];

    // UiConversationSample: the controllers, view models and script the assets name. UiSampleContent: the shared sample content writer and widget
    // asset builder. InputActions, UiWidget, UiScreens, Localization: the asset classes and texts the builders fill.
    protected override string[] PrivateDependencies =>
        ["UiConversationSample", "UiSampleContent", "InputActions", "Localization", "UiWidget", "UiScreens"];
}
