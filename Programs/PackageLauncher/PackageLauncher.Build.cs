using Rocks.Build;
using Rocks.Build.Rules;

// Starts the game of a package without a console window (Docs/Design/PackageLauncher.ko.md section 4). Windows only.
public sealed class PackageLauncherProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "PackageLauncher",
        ModuleDirectory = "Programs/PackageLauncher",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/PackageLauncher/Private"),
        WindowsSubsystem = WindowsSubsystem.Windows,
        PublicDependencies = ["Launch", "Core"]
    };
}
