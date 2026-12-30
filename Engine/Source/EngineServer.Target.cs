using Rocks.Build;
using Rocks.Build.Rules;

// The Engine target without client code (ROCKS_WITH_CLIENT_CODE=0, no ClientOnly modules). The Installed SDK export builds it as the Server variant,
// and the dedicated server targets of game projects link against it (Docs/Design/BuildTargets section 3.7).
public sealed class EngineServerTarget : TargetRules
{
    public override string Name => "EngineServer";

    public override TargetType Type => TargetType.Server;

    // Same modules as the Engine target: a game module builds against both variants.
    public override IReadOnlyList<string> Modules => ["ObjectSerialization", "Localization", "CoreTypeBindings", "Launch"];

    // Public headers must also compile without client code; only this target checks that combination.
    public override bool CheckPublicHeaders => true;

    // The Game and Server variants of the installed SDK carry no engine plugins (Docs/Design/BuildTargets section 3.9).
    public override bool AllowEnginePluginsEnabledByDefault => false;
}
