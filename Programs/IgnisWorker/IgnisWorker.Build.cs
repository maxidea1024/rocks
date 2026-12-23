using Rocks.Build;
using Rocks.Build.Rules;

/// <summary>
/// Static lighting bake worker program (Docs/Design/Ignis section 14.10.12, stage IG5e): the Launch entry point around IgnisRunner. The editor
/// and the commandlet start it next to their own executable (companion target). System error dialogs are suppressed (a worker must never block
/// on a dialog).
/// </summary>
public sealed class IgnisWorkerProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "IgnisWorker",
        ModuleDirectory = "Programs/IgnisWorker",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/IgnisWorker/Private"),
        PublicDependencies = ["Core", "Launch", "IgnisCore", "IgnisRunner"]
    };
}
