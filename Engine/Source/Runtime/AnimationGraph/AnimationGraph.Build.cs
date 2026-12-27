using Rocks.Build;
using Rocks.Build.Rules;

// Animation graph runtime (Docs/Design/AnimationGraph): the node type registry with the engine value and pose nodes, the AnimationGraph
// asset, the immutable program with its byte format and loader, the data shared by all playing characters and the value evaluator.
// Runtime module: cooked games and servers link it. The document tools and the compiler live in AnimationGraphTools.
public sealed class AnimationGraph : EngineModuleRules
{
    protected override string ModuleName => "AnimationGraph";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AnimationRuntime: clip and blend playback data. NodeGraph: the editor-only document field and node property records. CurveAssets:
    // the curve table of the curve nodes. Localization: the tooltip text of a parameter. The tests
    // build clips with the test support headers of AnimationRuntime.
    protected override string[] PublicDependencies => ["AnimationRuntime", "CurveAssets", "Localization", "NodeGraph"];

    // ContentHashing: the program hash the editor compares with its own compiled document (editor data builds only).
    protected override string[] PrivateDependencies => ["ContentHashing"];
}
