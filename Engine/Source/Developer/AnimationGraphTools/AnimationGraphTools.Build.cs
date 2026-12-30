using Rocks.Build;
using Rocks.Build.Rules;

// Animation graph tools (Docs/Design/AnimationGraph section 13): the node graph domain "Animation" (schema, pin type table and the
// document node types made from the runtime node registry), the document compiler that writes an animation graph program with located
// diagnostics, the asset reference arrays and the cook processor. Developer module: editor, cooker and tool programs link it, shipping
// runtime targets do not.
public sealed class AnimationGraphTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "AnimationGraphTools";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AnimationGraph: the graph asset, runtime node types and the program format. NodeGraph: documents, schema, registry, flattening and
    // migration. AssetCooker: the animation graph cook processor.
    protected override string[] PublicDependencies => ["AnimationGraph", "NodeGraph", "AssetCooker"];

    // ContentHashing: the program hash of the source map the editor matches with a running graph. AnimationTools: the key of the slot tags.
    // NodeGraphTools: the ends of a transition arrow and node positions. Localization: conditions written as text for tool tips.
    protected override string[] PrivateDependencies => ["AnimationTools", "ContentHashing", "Localization", "NodeGraphTools"];
}
