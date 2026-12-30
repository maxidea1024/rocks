using Rocks.Build;
using Rocks.Build.Rules;

// NVIDIA DLSS SDK (download origin: headers, NGX link library and nvngx_dlss.dll from the user store — Docs/Design/BuildTargets section 3.5,
// revision 45). The NvidiaDlss runtime plugin lists it as a private dependency.
public sealed class NvidiaDlss : ThirdPartyModuleRules
{
    protected override string ModuleName => "NvidiaDlss";

    // version.dll reads the file version of nvngx_dlss.dll (Docs/Design/Renderer section 50.8a).
    public override NativeModuleInput Configure(BuildContext context) => base.Configure(context) with
    {
        SystemLibraries = context.Platform == NativePlatform.Windows ? ["version"] : []
    };
}
