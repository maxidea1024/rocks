using Rocks.Build;
using Rocks.Build.Rules;

// Replication core of game networking (Docs/Design/GameNetworking chapter 6, stages NW5 and NW6): value quantization, field serializers, the
// replication schema built from registered types, the state store, and the object records of each connection. World and Gameplay do not depend on
// it; replicated fields carry their specifiers as data.
public sealed class NetReplication : EngineModuleRules
{
    protected override string ModuleName => "NetReplication";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // NetTransport: state frames are written into its packets. ObjectRuntime: value kinds, object handles and container value operations.
    protected override string[] PublicDependencies => ["NetBase", "NetTransport", "ObjectRuntime"];

    // Schema hashes are BLAKE3. CoreTypeBindings: the type ids of the math types that have their own encodings.
    protected override string[] PrivateDependencies => ["ContentHashing", "CoreTypeBindings"];
}
