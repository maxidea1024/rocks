using Rocks.Build;
using Rocks.Build.Rules;

// Commands of game networking for the command-line tool (Docs/Design/GameNetworking section 10.10, stage NW2): net-report reads packet capture
// files (.rnetcap). Developer module: the RocksCommandlet program registers the command, and EngineTests calls the function in process.
public sealed class NetCommandlets : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "NetCommandlets";

    protected override string[] PublicDependencies => ["NetTransport"];
}
