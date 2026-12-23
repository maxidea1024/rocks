using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Dedicated server sample of the engine (Docs/Design/BuildTargets section 3.7, BS7c): boots without a window, a graphics device or audio output and
// ticks one World with physics and navigation. Players join through NetGame, which DedicatedServer links (Docs/Design/GameNetworking section 5.11).
// The first executable that links the engine runtime with ROCKS_WITH_CLIENT_CODE=0.
public sealed class SandboxServerProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "SandboxServer",
        Type = ModuleType.ServerOnly,
        ModuleDirectory = "Programs/SandboxServer",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/SandboxServer/Private"),
        // Physics and Navigation offer their world subsystems to the game World through the module subsystem catalog.
        PublicDependencies = ["DedicatedServer", "Gameplay", "Launch", "Navigation", "Physics"]
    };
}
