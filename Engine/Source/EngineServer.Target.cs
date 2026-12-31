using Rocks.Build;
using Rocks.Build.Rules;

// The Engine target without client code (ROCKS_WITH_CLIENT_CODE=0, no ClientOnly modules). The Installed SDK export builds it as the Server variant,
// and the dedicated server targets of game projects link against it (Docs/Design/BuildTargets section 3.7).
public sealed class EngineServerTarget : TargetRules
{
    public override string Name => "EngineServer";

    public override TargetType Type => TargetType.Server;

    // Filled by the rule loader like the Engine target, without ClientOnly modules (Docs/Design/BuildTargets section 3.14).
    public override IReadOnlyList<string> Modules => [];

    public override bool BuildAllRuntimeModules => true;

    // Public headers must also compile without client code; only this target checks that combination.
    public override bool CheckPublicHeaders => true;

    // Carries the modules of every engine plugin and enables none, like the Engine target.
    public override bool CarryAllEnginePlugins => true;

    public override bool AllowEnginePluginsEnabledByDefault => false;
}
