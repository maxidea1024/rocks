using Rocks.Build;
using Rocks.Build.Rules;

// Optional UI presentation for the runtime HTTP image service.
public sealed class UiRemoteImage : EngineModuleRules
{
    protected override string ModuleName => "UiRemoteImage";

    protected override string[] PublicDependencies => ["UiCore", "RemoteImage"];
}
