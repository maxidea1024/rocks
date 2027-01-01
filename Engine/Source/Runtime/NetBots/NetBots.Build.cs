using Rocks.Build;
using Rocks.Build.Rules;

// Bots of game networking (Docs/Design/GameNetworking section 7.58, stage NW9g2): clients without a World that join a server, acknowledge and count
// what it sends, and report the levels a real client would have loaded. Knows no game types. Programs/NetBot, the bots inside a dedicated server and
// the NetLoad scenes use it.
public sealed class NetBots : EngineModuleRules
{
    protected override string ModuleName => "NetBots";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["NetReplication", "NetSession"];
}
