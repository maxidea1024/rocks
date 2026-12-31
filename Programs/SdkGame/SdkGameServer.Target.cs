using Rocks.Build;
using Rocks.Build.Rules;

public sealed class SdkGameServerTarget : TargetRules
{
    public override string Name => "SdkGameServer";

    public override TargetType Type => TargetType.Server;

    public override IReadOnlyList<string> Modules => ["SdkGameServerLaunch"];
}
