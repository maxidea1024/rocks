using Rocks.Build;
using Rocks.Build.Rules;

// Web page engine contract without UI or graphics (Docs/Design/UiToolkit/54-WebBrowser.ko.md): an engine plugin implements BrowserEngine and claims
// BrowserEngineRegistry; UiWebBrowser shows the pages.
public sealed class WebBrowser : EngineModuleRules
{
    protected override string ModuleName => "WebBrowser";

    protected override string[] PublicDependencies => ["Core", "Input"];
}
