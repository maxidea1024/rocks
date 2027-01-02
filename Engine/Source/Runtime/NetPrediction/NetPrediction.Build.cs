using Rocks.Build;
using Rocks.Build.Rules;

// Client prediction of game networking (Docs/Design/GameNetworking chapter 9b, stage NW11): the tick clock that keeps a client ahead of the server,
// the margin the server measures, the input queue, the history and the interpolation. Pure computation: every time comes in as an argument, and it
// knows no World. NetGame connects it.
public sealed class NetPrediction : EngineModuleRules
{
    protected override string ModuleName => "NetPrediction";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["NetReplication"];
}
