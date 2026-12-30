using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Terrain editor (Docs/Design/Terrain section 5.7, TN2d4): the editor side of terrain editing. Stage TN2d4a2 adds the undo record step of
// a terrain edit (TerrainRectChangeStep — a Strata structural step that swaps rectangle values and edit layer entries back and forth) and
// the editor change sink (TerrainEditorChangeSink) that gathers the TerrainTools change records of one operation into the open Transaction.
// Stages TN2d4c1-c3 add the merge processor (TerrainEditorMerge), the editor paint layer source (TerrainEditorPaintLayers) and the edit
// world service (TerrainEditorWorldService) that the module registers with the shell. Loaded at run time by the RocksStrata host
// (StrataFeatureModules, DynamicModules). A later stage adds the save side. Stage TN3c1 adds the editor collision source
// (TerrainEditorCollisionSource) that answers the merge with layer info collision values and physical material values.
public sealed class TerrainEditor : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "TerrainEditor";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell world services and fails without the shell, so hosts without a shell (EditorTests engine group starts)
    // never start it.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // EditorBackend: the Transaction history, the structural step interface and the recorded subobject entry points. TerrainTools: the change
    // sink interface, the change records and the swap functions. Terrain: the component edit source and the merge requests. World: the
    // edit World whose components the records name. TerrainMaterial: whether a terrain material can show painted holes (stage TN5f2).
    // MetaSchema: the reflected tool settings (stage TN6b2). Material: the new terrain material reference of those settings. Texture: their
    // brush texture reference (section 8.9.4, stage TN7c3). RenderBase: the pixels that script brushes read and write (section 18.6).
    protected override string[] PublicDependencies => ["Core", "MetaSchema", "ObjectRuntime", "EditorBackend", "Material", "RenderBase", "TerrainMaterial", "TerrainTools", "Terrain", "Texture", "World"];

    // Config: the merge processor reads the project setting TerrainSettings::updateEditLayersDuringInteractiveChanges from the World
    // settings context, and the tool preferences read and write the user layer. AssetDatabase: the paint layer and collision sources read
    // the layer info assets from the editor package set, and the tool preferences turn a material path into its asset id.
    // PhysicsAssets: the collision source reads physical material assets (ReadPhysicalBodyMaterial). ModuleLoader:
    // the module entry. EditorShellApi: finding the shell. EditorFramework: the shell module, so the module shuts down before the
    // shell's world service list that holds its registration token. EditorFramework, UiFramework and Localization also show the notice about
    // holes that stay invisible (section 14.7.4). EditorViewport: the terrain edit mode, its viewport input and its preview lines (section
    // 7.9.4, stage TN6b2). ToolElements and PlatformWindow: the message box that tells why a tool cannot be used, and its clipboard.
    // Input: the default keys of the mode commands. Task: the worker that reads height files (section 7.9.5, stage TN6b3). Inspector and
    // UiCore: the settings part of the mode panel and its elements. DesktopDialogs: choosing a height file (section 7.9.6, stage TN6b4).
    // LevelEditor: the edit modes the terrain mode registers with, and the viewport menu that gets the terrain view modes (section 7.9.7,
    // stage TN6b5). The module therefore starts after the level editor and shuts down before it. ReflectionText: the text of the sculpt
    // settings in the user layer (section 8.9.3, stage TN7b1). AssetRuntime and TextureTools: reading the source pixels of the brush texture
    // (section 8.9.4, stage TN7c3) and of the spline falloff modulation (section 8.12.3).
    // AssetCooker, MaterialCook and MaterialSchema: reading the grass outputs of saved terrain materials (section 6.8.2, stage TN11d1).
    // ContentHashing: the state of a texture that terrain texture patches read (section 15.5).
    // Progress: the window shown while grass maps are finished before a save. Engine: the list of background work, which tells whether
    // the shaders that a grass map waits for still make progress. EngineAssets: the asset manager of the edited World, which makes the
    // materials of the paint layer thumbnails (section 8.10.5, stage TN8d3).
    // WorldIntegration, Graphics and GraphicsTypes: copying heights and weights between the terrain and render targets
    // through the texture cache of the shell scene (section 17.7, stage TN15r1), and drawing script brushes (section 18.6).
    // ScriptRuntime and ScriptWorld: the code of the Sparks program bound to the edited World, whose change redraws script brushes
    // (section 18.7).
    protected override string[] PrivateDependencies => ["Config", "AssetCooker", "AssetDatabase", "AssetRuntime", "ContentHashing", "DesktopDialogs", "PhysicsAssets", "ModuleLoader", "EditorShellApi",
        "EditorFramework", "EditorViewport", "Engine", "EngineAssets", "Graphics", "GraphicsTypes", "Input", "Inspector", "LevelEditor", "Localization", "MaterialCook", "MaterialSchema", "PlatformWindow", "Progress", "ReflectionText", "ScriptRuntime", "ScriptWorld", "Task", "TextureTools", "ToolElements", "UiCore", "UiFramework", "WorldIntegration"];
}
