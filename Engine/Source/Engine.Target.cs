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

    // The SDK carries the modules of every engine plugin, and each game project chooses the plugins it enables. This target enables none itself
    // (Docs/Design/BuildTargets section 3.14).
    public override bool CarryAllEnginePlugins => true;

    public override bool AllowEnginePluginsEnabledByDefault => false;
}
