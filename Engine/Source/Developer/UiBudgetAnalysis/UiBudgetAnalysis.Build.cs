using Rocks.Build;
using Rocks.Build.Rules;

// UI budget analysis (Docs/Design/UiToolkit section 50.2 "UB"): reads the render lane CPU scopes and the GPU scopes and frames of a
// TraceModel into per-frame budget samples (render lane UI CPU, graph build, submit residual, GPU busy time, GPU frame span, per-pass
// GPU time). The inputs are TraceModel arrays, so the tests build them directly. Developer module: UiDemo --budget and the tests link
// it, shipping runtime targets do not.
public sealed class UiBudgetAnalysis : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "UiBudgetAnalysis";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Core: Array, Span, Result and StringView appear in the public headers. TraceAnalysis: the TraceModel record types.
    protected override string[] PublicDependencies => ["Core", "TraceAnalysis"];
}
