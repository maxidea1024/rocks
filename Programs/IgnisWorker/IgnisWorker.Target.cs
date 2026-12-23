using Rocks.Build.Rules;

// Static lighting bake worker (Docs/Design/Ignis section 14.10.12). Program targets that start it build it as a companion target
// (TargetRules.CompanionTargets) so it lands next to their executable with the same configuration. Game targets build it first as a
// prerequisite target with these rules and its own output (TargetRules.PrerequisiteTargets).
public sealed class IgnisWorkerTarget : TargetRules
{
    public override string Name => "IgnisWorker";

    // Development tool (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    // Companions share the host's macro combination (Docs/Design/BuildTargets section 3.1), and the hosts carry editor data.
    public override bool WithEditorData => true;

    public override IReadOnlyList<string> Modules => ["IgnisWorker"];
}
