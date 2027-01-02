using Rocks.Build;
using Rocks.Build.Rules;

// Game networking in the game framework (Docs/Design/GameNetworking section 5.11, stage NW4c): the network host of a GameInstance listens or
// connects, opens the world of the session and logs joined players in. Replication, RPC and prediction join it in later stages.
// Generated headers are <NetGame/**/*.generated.h>, module registration is rocks::generated::NetGame::RegisterModuleTypes, and the identity
// spec is NetGame.rocksids.json.
public sealed class NetGame : EngineModuleRules
{
    protected override string ModuleName => "NetGame";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime: the reflected NetPlayer. NetReplication, NetPrediction: the RPC limits and the tick clock in the host settings.
    protected override string[] PublicDependencies => ["ObjectRuntime", "Gameplay", "NetPrediction", "NetReplication", "NetSession"];

    // Prefab, AssetRuntime: actors the server spawned from a prefab are created from the same prefab. ContentHashing: their entity IDs and the
    // schema hash of the join request. ObjectSerialization: the class defaults in that hash. EngineAssets: the content hash of the cooked manifest.
    // NetBots: the bots a dedicated server runs itself (net.bots.count).
    protected override string[] PrivateDependencies =>
        ["AssetRuntime", "Config", "ContentHashing", "Engine", "EngineAssets", "NetBots", "NetDiagnostics", "ObjectSerialization", "Prefab"];
}
