using Rocks.Build.Rules;

// UI conversation sample (Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md section 53.9.5, stage UH4d): the dialogue screen (rich
// text revealed cluster by cluster, inline key widgets, choices), the chat screen (history list, input box, send button) and the subtitle reel.
// The plugin descriptor (UiConversationSample.rocksplugin) gives the module type (Runtime: the cook and the game both need the types) and
// folder. It is disabled by default; the Sandbox test content project enables it. Plugin modules may depend on engine modules, never the
// reverse (Docs/Design/BuildTargets BD39). Generated headers are <UiConversationSample/<Header>.generated.h>; the module entry registers the
// types when the module starts, and the identity spec is UiConversationSample.rocksids.json.
public sealed class UiConversationSample : PluginModuleRules
{
    protected override string ModuleName => "UiConversationSample";

    // AssetRuntime: the conversation script asset. ObjectRuntime: the reflected view models. Localization: Text lines. UiWidget: the entry
    // widget, rich text, lists and input box. UiScreens: the two screens. EngineAudio and AudioAssets: the subtitle list the reel fills.
    protected override string[] PublicDependencies =>
        ["Core", "ObjectRuntime", "AssetRuntime", "Localization", "UiWidget", "UiScreens", "AudioAssets", "EngineAudio"];

    // TextLayout: Unicode whitespace of the chat message trim. UiFramework: the frame timer of the dialogue reveal.
    protected override string[] PrivateDependencies => ["TextLayout", "UiFramework"];
}
