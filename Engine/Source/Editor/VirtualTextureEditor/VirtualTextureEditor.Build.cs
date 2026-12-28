using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Virtual texture editing (Docs/Design/VirtualTexture section 9.1, stages VT7a to VT7e), the counterpart of the UE VirtualTexturingEditor module.
// Stage VT7a fits a virtual texture volume to the primitives that draw to its texture (Set Bounds) and copies the bounds of an actor to
// another one (BoundsCopyComponent). Stage VT7b shows the size, formats and memory of a virtual texture and lets the fields that take
// virtual textures accept nothing else. Stage VT7c creates the volumes that a terrain needs (TerrainVolumes). Stage VT7e adds a status row
// that tells why a volume or a primitive does not work (VirtualTextureStatus). Loaded at run time by the RocksStrata host (StrataFeatureModules, DynamicModules).
public sealed class VirtualTextureEditor : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "VirtualTextureEditor";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // RenderData: the virtual texture values in the terrain fit. ObjectRuntime: the object handles of the volumes.
    protected override string[] PublicDependencies => ["Core", "RenderData", "ObjectRuntime"];

    // ModuleLoader and EditorShellApi: the module entry and the shell it extends. World, WorldIntegration, Terrain: the components, the volume
    // and the terrain it aligns to. VirtualTextureTypes, AssetDatabase, AssetRuntime: the virtual texture asset read from the editor packages.
    // LevelAssetsEditor: the sizes of meshes that are not loaded yet (AssetBoundsReader). EditorBackend: the open World and its undo record.
    // Renderer, GraphicsTypes: the formats and the memory of a texture on the editor device. ObjectRuntime (public): display names.
    // MaterialSchema, RendererShaders: whether a material writes what a virtual texture stores.
    // Inspector: the details rows. EditorFramework: the notification and the editor device. UiFramework, UiCore: the buttons.
    // ToolElements: the box of the status row. Localization: their texts.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "EditorShellApi", "World", "WorldIntegration", "Terrain", "VirtualTextureTypes", "AssetDatabase", "AssetRuntime",
        "LevelAssetsEditor", "Renderer", "RendererShaders", "MaterialSchema", "GraphicsTypes", "EditorBackend", "Inspector", "EditorFramework",
        "ToolElements", "UiFramework", "UiCore", "Localization"
    ];
}
