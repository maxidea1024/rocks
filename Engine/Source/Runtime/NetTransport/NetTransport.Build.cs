using Rocks.Build;
using Rocks.Build.Rules;

// Connections of game networking (Docs/Design/GameNetworking chapter 3, stage NW2): the encrypted handshake and its defenses, packet numbers and
// acknowledgements, frames, keep-alive and timeouts, the connection event history and the packet capture ring and file format. Depends on Core
// layer modules, NetBase and NetSocket only, so tool programs such as the matchmaking server use it without the engine.
public sealed class NetTransport : EngineModuleRules
{
    protected override string ModuleName => "NetTransport";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["NetSocket", "Crypto"];

    // Task: the receive lane. Config: the net.conn, net.handshake, net.recv, net.socket, net.capture, net.stats and net.sim console variables (NetTransportSettings.h).
    protected override string[] PrivateDependencies => ["Config", "Task"];
}
