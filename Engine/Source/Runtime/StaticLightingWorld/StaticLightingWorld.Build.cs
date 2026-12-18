using Rocks.Build;
using Rocks.Build.Rules;

// StaticLightingWorld module (Docs/Design/Ignis section 14.6.8, stage IG1b2): the World side of the Ignis static lighting data.
// LevelLightingRegistry is the World subsystem that registers the LevelLightingData of each adopted Level (the asset lease, a copy of
// its tables and the atlas texture ids), answers the renderer's lookups by light bake key and notifies the renderer per Level when
// lighting appears or goes away. It also holds the editor only validity hook (LightingValidityProvider, set by Ignis) and the component
// light bake key function shared by the runtime proxy lookup and the bake extraction.
public sealed class StaticLightingWorld : EngineModuleRules
{
    protected override string ModuleName => "StaticLightingWorld";

    protected override UnityMode Unity => UnityMode.On;

    // StaticLighting: the data types, the table search and the light bake key hash. World: the World subsystem base, the level listener
    // and the entity references of the component key.
    protected override string[] PublicDependencies => ["StaticLighting", "World"];

    // Engine and EngineAssets: the engine AssetManager the registry binds to (EngineAssetsSubsystem). ModuleLoader: the module object
    // offers the registry in the World subsystem catalog (Docs/Design/EngineRuntime chapter 40 ERD135).
    protected override string[] PrivateDependencies => ["Engine", "EngineAssets", "ModuleLoader"];
}
