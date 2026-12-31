using Rocks.Build.Rules;

public sealed class SdkGameTarget : TargetRules
{
    public override string Name => "SdkGame";

    public override IReadOnlyList<string> Modules => ["SdkGameLaunch"];
}
