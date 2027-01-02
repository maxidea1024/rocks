using Rocks.Build;
using Rocks.Build.Rules;

// Commands of game networking for the command-line tool (Docs/Design/GameNetworking section 10.10, stages NW2 and NW4): net-report reads packet
// capture files (.rnetcap) and net-query asks servers for their status or finds them on the LAN. Developer module: the RocksCommandlet program registers the commands, and EngineTests calls the functions in process.
public sealed class NetCommandlets : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "NetCommandlets";

    protected override string[] PublicDependencies => ["NetSession"];

    // NetReplication: the notes of a capture name objects, fields and RPCs, and its readers decode the values.
    protected override string[] PrivateDependencies => ["NetReplication"];
}
