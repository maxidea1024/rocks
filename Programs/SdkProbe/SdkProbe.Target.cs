using Rocks.Build.Rules;

// Small engine target for the tests of the installed SDK export and the game build (Rocks.Build.IntegrationTests). The Engine target builds every engine
// runtime module, which is too much for tests that export an SDK several times; CI builds the full SDK in its own job (Docs/Design/BuildTargets section
// 3.14). Not for games.
public sealed class SdkProbeTarget : TargetRules
{
    public override string Name => "SdkProbe";

    // The core modules that the project templates and the integration test games use. CoreTypeBindings: Core value type reflection bindings
    // (Docs/Design/ReflectionFoundations.ko.md section 4.5). Launch: the common entry layer of game executables.
    public override IReadOnlyList<string> Modules => ["ObjectSerialization", "Localization", "CoreTypeBindings", "Launch"];

    public override bool CheckPublicHeaders => true;

    public override bool AllowEnginePluginsEnabledByDefault => false;
}
