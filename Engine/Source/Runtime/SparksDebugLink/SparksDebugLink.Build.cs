using Rocks.Build;
using Rocks.Build.Rules;

// Transport between the Sparks debug adapter and a running game (Docs/Design/SparksDebugger.ko.md section 5.2, stage DB4): message
// framing over the local channel, the version handshake and the game side server threads. It does not know what the messages mean.
// Release targets do not link it.
public sealed class SparksDebugLink : EngineModuleRules
{
    protected override string ModuleName => "SparksDebugLink";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core"];
}
