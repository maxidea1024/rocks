using Rocks.Build;
using Rocks.Build.Rules;

// Sessions of game networking (Docs/Design/GameNetworking chapter 5, stage NW4a): the messages a player joins with, their verification, sign-in and
// the limits before it. Knows no engine types, so bots and tests join a server without a World; NetGame connects it to the game framework.
public sealed class NetSession : EngineModuleRules
{
    protected override string ModuleName => "NetSession";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["NetTransport", "Crypto"];

    // The net.session console variables (NetSessionSettings.h).
    protected override string[] PrivateDependencies => ["Config"];
}
