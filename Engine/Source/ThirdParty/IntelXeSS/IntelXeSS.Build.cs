using Rocks.Build;
using Rocks.Build.Rules;

// Intel XeSS SDK (download origin: headers and libxess.dll from the user store — Docs/Design/BuildTargets section 3.5,
// revision 45; no link library, the plugin opens libxess.dll at run time — Docs/Design/Renderer section 50.8 UP4b). The
// IntelXeSS runtime plugin lists it as a private dependency.
public sealed class IntelXeSS : ThirdPartyModuleRules
{
    protected override string ModuleName => "IntelXeSS";
}
