using Rocks.Build;
using Rocks.Build.Rules;

// Embree 4.5.0 (Apache-2.0): CPU ray tracing for the static lighting baker (Docs/Design/Ignis section 14.10.2). Imported for triangle and
// instance scenes with single rays. ThirdParty.json in the same folder pins the sources, licenses and file hashes; Rocks.patch replaces the
// approximate reciprocal instructions, whose result bits differ between CPU vendors.
public sealed class Embree : ThirdPartyModuleRules
{
    protected override string ModuleName => "Embree";

    // advapi32: common/sys/alloc.cpp reads the process token (OpenProcessToken) when it looks for large page support.
    public override NativeModuleInput Configure(BuildContext context) => base.Configure(context) with
    {
        SystemLibraries = context.Platform == NativePlatform.Windows ? ["advapi32"] : []
    };
}
