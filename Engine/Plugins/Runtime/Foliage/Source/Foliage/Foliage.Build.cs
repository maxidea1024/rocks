using Rocks.Build;
using Rocks.Build.Rules;

// Foliage runtime (Docs/Design/Foliage chapters 2 and 8): what is placed (FoliageType and FoliageTypeStaticMesh), the project settings
// (FoliageSettings) and the console variables. The plugin descriptor (Foliage.rocksplugin) gives the module type and folder. Plugin modules may
// depend on engine modules, never the reverse (Docs/Design/BuildTargets BD39). Generated headers are <Foliage/<Header>.generated.h>, module
// registration is rocks::RegisterFoliageTypes, and the identity spec is Foliage.rocksids.json.
public sealed class Foliage : PluginModuleRules
{
    protected override string ModuleName => "Foliage";

    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime: reflection. AssetRuntime: the Asset base of the foliage types. Collision: the body settings of a type. CoreTypeBindings:
    // reflection of the math fields. CurveAssets: the curves of procedural placement. Mesh and Material: what a type draws. Terrain: the paint layers a type grows on. World: the component enums a type copies to its components and the
    // world subsystem. WorldIntegration: the instanced mesh component that shows a block.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "AssetRuntime", "Collision", "CoreTypeBindings", "CurveAssets", "Material", "Mesh", "Terrain", "World", "WorldIntegration"];

    // Config: the settings and console variables the module object registers. ContentHashing: the hash of where the plants of a block stand,
    // which tells whether baked lighting still matches them. EngineAssets: the subsystem loads the foliage types through
    // ComponentAssetLoader. ModuleLoader: the module object.
    protected override string[] PrivateDependencies => ["Config", "ContentHashing", "EngineAssets", "ModuleLoader"];
}
