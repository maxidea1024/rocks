using Rocks.Build;
using Rocks.Build.Rules;

// GGX linearly transformed cosine (LTC) table fitter (Docs/Design/Renderer section 32.14 RS9e2a).
// It writes Engine/Source/Runtime/Renderer/Private/LtcGgxTable.h, which is checked in. It is a
// development tool, not part of the product runtime.
// Build with `--target LtcFit --configuration Release` and run `LtcFit <path of LtcGgxTable.h>`.
public sealed class LtcFitProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "LtcFit",
        ModuleDirectory = "Programs/LtcFit",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/LtcFit/Private"),
        PublicDependencies = ["Launch", "Core"]
    };
}
