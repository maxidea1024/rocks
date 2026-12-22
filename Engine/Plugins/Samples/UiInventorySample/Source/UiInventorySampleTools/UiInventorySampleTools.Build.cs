using Rocks.Build.Rules;

// UI inventory sample content tools (Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md section 53.7.5 item 6 c, stage UH3e3): the
// ui-inventory-content command of RocksCommandlet writes the inventory input actions, input context and the two widget assets with fixed ids.
// Developer module of the UiInventorySample plugin, only in targets with editor data (it links the asset database): Commandlet and EngineTests
// link it, game targets such as Sandbox link only the Runtime module.
public sealed class UiInventorySampleTools : PluginModuleRules
{
    protected override string ModuleName => "UiInventorySampleTools";

    // Core: the commandlet output and Result types in the public headers. ObjectRuntime: AssetId and object handles.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime"];

    // UiInventorySample: the controllers and view models the assets name. UiSampleContent: the shared sample content writer (lock, trash,
    // roll back). InputActions, UiWidget, UiScreens, Localization: the asset classes and texts the builders fill.
    protected override string[] PrivateDependencies =>
        ["UiInventorySample", "UiSampleContent", "InputActions", "Localization", "UiWidget", "UiScreens"];
}
