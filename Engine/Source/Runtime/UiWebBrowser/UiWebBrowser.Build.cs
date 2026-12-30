using Rocks.Build;
using Rocks.Build.Rules;

// Shows web pages in the UI (Docs/Design/UiToolkit/54-WebBrowser.ko.md): the element, its per-application presenter and the widget. The page engine
// comes from a plugin through WebBrowser, so linking this module does not ship one.
public sealed class UiWebBrowser : EngineModuleRules
{
    protected override string ModuleName => "UiWebBrowser";

    protected override string[] PublicDependencies => ["UiWidget", "UiFramework", "UiCore", "WebBrowser"];
}
