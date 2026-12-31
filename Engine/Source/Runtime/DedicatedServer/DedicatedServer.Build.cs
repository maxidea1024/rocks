using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Frame loop and boot of dedicated server executables (Docs/Design/BuildTargets section 3.7, BS7c): the server launch module of a game calls
// RunDedicatedServer. No window, graphics device, audio output or input.
public sealed class DedicatedServer : EngineModuleRules
{
    protected override string ModuleName => "DedicatedServer";

    protected override ModuleType ModuleType => ModuleType.ServerOnly;

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Gameplay: the game start description the launch module fills. Launch: the application context and the termination request.
    protected override string[] PublicDependencies => ["Engine", "Gameplay", "Launch"];

    // HostConfig, LogHost, TraceControl, TraceCapture: the settings, log and trace boot. Localization: the source text provider.
    // NetSession: the net.tick.rate console variable. NetGame: the network host of the game, so that every dedicated server takes players.
    // NetDiagnostics: whether the writer of the server metrics is stuck at exit.
    protected override string[] PrivateDependencies =>
        ["HostConfig", "Projects", "LogHost", "TraceControl", "TraceCapture", "Localization", "NetSession", "NetGame",
            "NetDiagnostics"];
}
