using Rocks.Build;
using Rocks.Build.Rules;

// The SdkProbe target without client code, for the Server variant of the same tests (Docs/Design/BuildTargets section 3.14).
public sealed class SdkProbeServerTarget : TargetRules
{
    public override string Name => "SdkProbeServer";

    public override TargetType Type => TargetType.Server;

    // The core modules that the project templates and the integration test games use. CoreTypeBindings: Core value type reflection bindings
    // (Docs/Design/ReflectionFoundations.ko.md section 4.5). Launch: the common entry layer of game executables.
    public override IReadOnlyList<string> Modules => ["ObjectSerialization", "Localization", "CoreTypeBindings", "Launch"];

    public override bool CheckPublicHeaders => true;

    public override bool AllowEnginePluginsEnabledByDefault => false;
}
