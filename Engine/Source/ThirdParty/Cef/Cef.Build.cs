using Rocks.Build;
using Rocks.Build.Rules;

// Chromium Embedded Framework (no sources: Docs/Design/BuildTargets section 3.5). WebBrowserChromium includes the C API headers and opens libcef at
// run time. The runtime files are copied to <out>/bin/Cef.
public sealed class Cef : ThirdPartyModuleRules
{
    protected override string ModuleName => "Cef";
}
