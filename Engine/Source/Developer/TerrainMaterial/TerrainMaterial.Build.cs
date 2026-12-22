using Rocks.Build;
using Rocks.Build.Rules;

// Terrain material nodes (Docs/Design/Terrain section 14.6.3, stage TN5c1): the eight Terrain.* nodes (the counterparts of the UE landscape
// material expressions) with their reflected property structs, dynamic pins, lowering functions and the two custom outputs. The module object
// registers them with the material compiler while the module is started (RegisterMaterialNodes). A program that cooks or edits materials starts
// it through the asset type module list (AssetTypeSession AssetTypeModules). Generated headers are <TerrainMaterial/Nodes/*.generated.h>, module
// registration is rocks::RegisterTerrainMaterialTypes, and the identity spec is TerrainMaterial.rocksids.json.
// Developer module: the cooker and the editor link it, shipping runtime targets do not (a cooked material has no graph).
public sealed class TerrainMaterial : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "TerrainMaterial";

    protected override UnityMode Unity => UnityMode.On;

    // MaterialCompiler: the node module descriptor and the lowering API. MaterialSchema: the node definitions and the asset reference value.
    // CoreTypeBindings: the reflected vector type of the constant layer inputs.
    protected override string[] PublicDependencies => ["Core", "CoreTypeBindings", "MaterialCompiler", "MaterialSchema"];

    // Terrain: the name of the hole layer the visibility mask reads. DeterministicMath: the rotation constants of the layer coordinates have
    // the same bytes on every cooking host. ModuleLoader: the module lifetime object.
    protected override string[] PrivateDependencies => ["DeterministicMath", "ModuleLoader", "NodeGraph", "Terrain"];
}
