using Rocks.Build;
using Rocks.Build.Rules;

// StaticLightingTypes module (Docs/Design/Ignis section 14.8.1, stage IG3a, decision IGD31): the light bake settings types that both
// the World (WorldSettings lightBakeSettings) and StaticLighting (the LevelLightingData header snapshot) use. It holds
// LightBakeWorldSettings, its enums and the range check, and the project settings of static lighting (StaticLightingSettings, section
// 14.15.3), which the bake and the renderer read. It stays small so the World does not see the texture and asset modules
// StaticLighting needs. Generated headers are <StaticLightingTypes/*.generated.h>, module registration is
// rocks::RegisterStaticLightingTypesTypes, and the identity spec is StaticLightingTypes.rocksids.json.
public sealed class StaticLightingTypes : EngineModuleRules
{
    protected override string ModuleName => "StaticLightingTypes";

    protected override UnityMode Unity => UnityMode.On;

    // Core: math and colors. ObjectRuntime: reflection and module registration. CoreTypeBindings: reflection of the LinearColor field.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "CoreTypeBindings"];

    // Config: the settings registration of the module object (StaticLightingSettings).
    protected override string[] PrivateDependencies => ["Config"];
}
