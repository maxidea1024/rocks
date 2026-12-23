using Rocks.Build.Rules;

// UI inventory sample (Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md section 53.7.5 item 6 b, stage UH3e2): the item and
// inventory view models, the inventory screen (tile view and list view behind a widget switcher — use, switch view, back) and the list entry
// widget. The plugin descriptor (UiInventorySample.rocksplugin) gives the module type (Runtime: the cook and the game both need the types)
// and folder. It is disabled by default; the Sandbox test content project enables it, and the Sandbox, UiDemo, Commandlet and EngineTests
// targets link it. Plugin modules may depend on engine modules, never the reverse (Docs/Design/BuildTargets BD39). Generated headers are
// <UiInventorySample/<Header>.generated.h>; the module entry registers the types when the module starts, and the identity spec is
// UiInventorySample.rocksids.json.
public sealed class UiInventorySample : PluginModuleRules
{
    protected override string ModuleName => "UiInventorySample";

    // ObjectRuntime: the reflected view models. Localization: Text item names. UiWidget: the entry widget, lists and switcher. UiScreens:
    // the inventory screen.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "Localization", "UiWidget", "UiScreens"];
}
