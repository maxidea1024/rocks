using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Material editor (Docs/Design/MaterialEditor section 5.8, ME1c): registers the Material asset kind, the material asset editor (a window
// with a dock area of Viewport, Details and Graph tabs on the shell asset editor host) and the material pre-save hook (references are
// matched before a save). The node registry reuses the MaterialCook catalog. Loaded at run time by the RocksStrata host
// (StrataFeatureModules, DynamicModules) after Inspector and GraphView.
public sealed class EditorMaterial : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorMaterial";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell extensions and fails without the shell.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // ObjectRuntime and MetaSchema: the material editor user settings (their generated Settings reflection). CoreTypeBindings: their colors.
    // MaterialSchema, RenderData: the values of the instance editor (section 15.5).
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "MetaSchema", "CoreTypeBindings", "MaterialSchema", "RenderData"];

    // ModuleLoader: the module entry. EditorShellApi: finding the shell. EditorFramework: the shell extensions (asset kind, asset editor,
    // pre-save hook) and the command sets. EditorBackend: graph editing sessions and the pre-save hook arguments. GraphView: the graph
    // canvas and its session model. AssetDatabase: the editor package set. AssetCooker: the dependency opener of the reference sync.
    // MaterialCook: the node catalog, the reference sync and the texture facts. MaterialCompiler: the sampler type of a texture and the
    // pins of a function call. Material, MaterialSchema, NodeGraph: the material type and its graph.
    // NodeGraphTools: the fragment JSON context of the canvas clipboard.
    // ToolElements, UiFramework, UiCore: the dock area and the tab labels. Localization: the tab and kind names.
    // EditorViewport, World, WorldIntegration, EngineAssets, AssetRuntime and Mesh: the material preview (sections 6 and 12.5). RenderData: the material domain.
    // Inspector, CurveAssets, CurveAtlas, Texture, VirtualTextureTypes, PhysicsAssets, Font: the asset cell of material asset references and the classes it accepts.
    // TargetProfiles, ShaderCore: the shader format the diagnosis translates for (section 11). PlatformWindow: copying diagnostics.
    // ShaderCompiler: the compile failures of material shaders (section 11.6). ContentHashing: telling edits the translation key leaves out.
    // RenderBase, MaterialRuntime: the pictures inside the nodes (section 12.5b): the shader host, the texture handles and the slots.
    // RendererShaders, UiRender: the names of the shaders whose instructions the Platform Stats tab counts (section 14.6).
    // SettingsEditor: opening the settings of the material editor from the preview menu (section 12.5c).
    // Config: the user settings. PlatformBase: the self-test wait limit and the file system of the user settings.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "EditorShellApi", "EditorFramework", "EditorBackend", "GraphView", "AssetDatabase",
        "AssetCooker", "MaterialCook", "MaterialCompiler", "Material", "NodeGraph", "NodeGraphTools", "ToolElements", "UiFramework", "UiCore",
        "Localization", "EditorViewport", "World", "WorldIntegration", "EngineAssets", "AssetRuntime", "Mesh", "Config", "PlatformBase",
        "Inspector", "CurveAssets", "CurveAtlas", "Texture", "PhysicsAssets", "TargetProfiles", "ShaderCore", "PlatformWindow",
        "ShaderCompiler", "ContentHashing", "RenderBase", "MaterialRuntime", "RendererShaders", "UiRender",
        "SettingsEditor", "VirtualTextureTypes", "Font"
    ];
}
