using Rocks.Build;
using Rocks.Build.Rules;

// Standalone, cooked desktop executable. No runtime shader compiler.
public sealed class BreakwaterTarget : TargetRules
{
    public override string Name => "Breakwater";

    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["Breakwater"];

    public override bool CheckPublicHeaders => true;
}
