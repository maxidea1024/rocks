using Rocks.Build;
using Rocks.Build.Rules;

// Diagnostics of game networking (Docs/Design/GameNetworking chapter 10, stage NW2): the net.* console commands over the live endpoints, packet
// capture files written on request and after an abnormal close, and applying the net.sim.* console variables. It draws nothing; overlays and editor
// panels read its data.
public sealed class NetDiagnostics : EngineModuleRules
{
    protected override string ModuleName => "NetDiagnostics";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["NetTransport"];

    protected override string[] PrivateDependencies => ["Config"];
}
