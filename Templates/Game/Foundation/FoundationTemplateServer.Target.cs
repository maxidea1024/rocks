using Rocks.Build;
using Rocks.Build.Rules;

public sealed class FoundationTemplateServerTarget : TargetRules
{
    // The dedicated server: no client code (ROCKS_WITH_CLIENT_CODE=0) and no ClientOnly modules. It links the Server variant of the
    // installed SDK and the same game module as the Game target.
    public override string Name => "FoundationTemplateServer";

    public override TargetType Type => TargetType.Server;

    public override IReadOnlyList<string> Modules => ["FoundationTemplateServerLaunch"];
}
