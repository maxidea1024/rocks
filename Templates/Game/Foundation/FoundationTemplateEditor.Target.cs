using Rocks.Build;
using Rocks.Build.Rules;

public sealed class FoundationTemplateEditorTarget : TargetRules
{
    // The Editor target name is fixed as <Project>Editor. It builds the game module as a shared library next to the installed SDK
    // Rocks Strata and writes the project module manifest that Rocks Strata attaches when it opens this project.
    public override string Name => "FoundationTemplateEditor";

    public override TargetType Type => TargetType.Editor;

    public override IReadOnlyList<string> Modules => ["FoundationTemplate"];
}
