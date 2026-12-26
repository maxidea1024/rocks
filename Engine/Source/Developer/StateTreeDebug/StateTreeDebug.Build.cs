using Rocks.Build;
using Rocks.Build.Rules;

// State tree debugging (Docs/Design/StateTree sections 14.6 and 14.7): reads the state tree records of a trace into timelines per run (events,
// frames, active state changes) and describes events as text. The record layout is StateTree's StateTreeTraceLayout. Developer module: tools and
// tests link it, shipping runtime targets do not.
public sealed class StateTreeDebug : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "StateTreeDebug";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // StateTree: the event enums and handles appear in the recorded types. TraceAnalysis: TraceStreamDecoder is the input.
    protected override string[] PublicDependencies => ["Core", "StateTree", "TraceAnalysis"];

    // Not used by the public headers: TraceFormat names the loss records.
    protected override string[] PrivateDependencies => ["TraceCapture"];
}
