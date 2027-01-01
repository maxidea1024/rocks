using Rocks.Build;
using Rocks.Build.Rules;

// The testable part of Programs/NetBot (Docs/Design/GameNetworking section 7.58, stage NW9g2): reads its command line, asks a server for its status,
// runs a crowd of bots against it, follows the list of levels the server writes, and reports what the bots received.
public sealed class NetBotTool : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "NetBotTool";

    protected override string[] PublicDependencies => ["NetBots", "NetSession"];
}
