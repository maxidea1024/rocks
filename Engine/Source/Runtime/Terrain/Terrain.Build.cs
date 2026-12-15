using Rocks.Build;
using Rocks.Build.Rules;

// Terrain module (Docs/Design/Terrain, CR35): the runtime side of the Rocks counterpart of the UE Landscape. Stage TN1a is the World
// independent core: the size rules (TerrainSizing), the 16 bit height codec (TerrainHeightCodec), the paint layer blend values that
// the edit layer merge reads (TerrainLayerBlendMethod, TerrainPaintLayerBlend) and, in editor data builds only, the edit source of a
// component (TerrainComponentEditData) with its byte format (TerrainEditDataFormat). Generated headers are <Terrain/*.generated.h>,
// module registration is rocks::RegisterTerrainTypes, and the identity spec is Terrain.rocksids.json.
public sealed class Terrain : EngineModuleRules
{
    protected override string ModuleName => "Terrain";

    protected override UnityMode Unity => UnityMode.On;

    // Core: containers, results and the byte reader and writer of the edit data format. ObjectRuntime: reflection of the blend
    // method enum and the AssetId that names a paint layer.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime"];
}
