using Rocks.Build;
using Rocks.Build.Rules;

// Terrain module (Docs/Design/Terrain, CR35): the runtime side of the Rocks counterpart of the UE Landscape. Stage TN1a is the World
// independent core: the size rules (TerrainSizing), the 16 bit height codec (TerrainHeightCodec), the paint layer blend values that
// the edit layer merge reads (TerrainLayerBlendMethod, TerrainPaintLayerBlend) and, in editor data builds only, the edit source of a
// component (TerrainComponentEditData) with its byte format (TerrainEditDataFormat). Stage TN1f adds the component grid lookup
// (TerrainComponentGrid) and the World independent height query (TerrainHeightQuery — vertex height, the Chaos triangle
// interpolation and normal, and the double sided ray cast with component and 4 x 4 quad block height bounds). Stage TN2a adds the
// paint layer definition asset (TerrainLayerInfo), the project settings (TerrainSettings), the edit layer classes (TerrainEditLayer and
// its standard, spline and procedural kinds) and the hole layer engine asset id. Stage TN2b1 adds the actors (TerrainProxy, Terrain,
// TerrainRegion) and the component (TerrainComponent) with its registration rules. Stage TN11a adds the grass type asset (TerrainGrassType) and stage TN11b
// the grass map of a component (TerrainGrassMap) with the placement of its instances (TerrainGrassPlacement). Stage TN11c
// adds the grass of a World (TerrainGrassSystem): what the last views see is placed on worker threads and shown by transient grass actors
// (TerrainGrassActor, GrassInstancedStaticMeshComponent). Stage TN11g2 plants the grass around a place the camera is about to
// move to (TerrainGrassHold). Stage TN10a1 adds the editor only splines
// (TerrainSplinesComponent, its points and segments, and the World independent curve math in TerrainSplineGeometry). Generated headers
// are <Terrain/*.generated.h>, module registration is rocks::RegisterTerrainTypes, and the identity spec is Terrain.rocksids.json.
public sealed class Terrain : EngineModuleRules
{
    protected override string ModuleName => "Terrain";

    protected override UnityMode Unity => UnityMode.On;

    // Core: containers, results and the byte reader and writer of the edit data format. ObjectRuntime: reflection and the AssetId that
    // names a paint layer. AssetRuntime: the Asset base of TerrainLayerInfo. PhysicsAssets and Texture: the physical material and the
    // spline falloff modulation texture a layer info references. CoreTypeBindings: reflection of the Name, Guid, LinearColor, IntVec2 and
    // box fields. World: the Actor and PrimitiveComponent bases of the terrain actors and component. Material: the terrain material and
    // its per LOD overrides. Mesh: the static mesh a grass variety places (Docs/Design/Terrain section 6.8.1).
    // WorldIntegration: the instance batch the grass placement makes and the instanced mesh component that draws it (section 6.8.3).
    // LevelAssets: the level a Polyte mesh group reads its heights from (TerrainPolyteGroup, section 16.2).
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "AssetRuntime", "PhysicsAssets", "Texture", "CoreTypeBindings", "World", "Material", "Mesh", "WorldIntegration", "LevelAssets"];

    // Compression: the lossless storage of the cooked terrain textures (TerrainTextureCodec, Docs/Design/Terrain section 9.7.2).
    // Config: the settings registration of the module object (TerrainSettings). ContentHashing: the engine content hash that picks the
    // usage debug color of a new layer info. The console variables of the terrain LOD use Config too. ModuleLoader: the module object offers its World subsystem (TerrainWorldSubsystem) in the
    // World subsystem catalog (Docs/Design/EngineRuntime chapter 40 ERD135). RenderData: the terrain render values the component sends
    // through the World terrain render scene (Docs/Design/Renderer section 45.2.1). MaterialSchema: the layer name rule of the material
    // combination text and the names of the generated layer parameters (Docs/Design/Terrain sections 14.5.1 and 14.7.2). EngineAssets: the
    // asset manager of the World, which makes paint layer combinations that are not saved yet (section 14.7.2) and loads the grass types. Task: the worker
    // threads that place the grass (section 6.8.4).
    protected override string[] PrivateDependencies => ["Compression", "Config", "ContentHashing", "EngineAssets", "MaterialSchema", "ModuleLoader", "RenderData", "Task"];
}
