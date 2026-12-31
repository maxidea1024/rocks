using Rocks.Build.Rules;

// Target that builds all engine runtime modules (counterpart of UE's Engine/Source/*.Target.cs). It is the default target of the Installed SDK export,
// and game projects depend on the modules this target builds. It has no executable: a game links only the modules it depends on.
public sealed class EngineTarget : TargetRules
{
    public override string Name => "Engine";

    // The rule loader fills the list from Core/Source/Runtime and Engine/Source/Runtime (Docs/Design/BuildTargets section 3.14). A module that the SDK
    // cannot carry declares SdkExclusionReason in its own rule.
    public override IReadOnlyList<string> Modules => [];

    public override bool BuildAllRuntimeModules => true;

    public override bool CheckPublicHeaders => true;

    // The Game variant of the installed SDK carries no engine plugins (the Editor variant does — Docs/Design/RocksStrata section 30.4 1), so
    // plugins enabled by default (GltfImporter, UsdImporter) stay off here (Docs/Design/BuildTargets section 3.9, revision 42).
    public override bool AllowEnginePluginsEnabledByDefault => false;
}
