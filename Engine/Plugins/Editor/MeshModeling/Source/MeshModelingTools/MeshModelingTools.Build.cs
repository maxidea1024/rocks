using Rocks.Build;
using Rocks.Build.Rules;

// The mesh tools and the session that runs them (Docs/Design/MeshModeling chapter 2). It knows no asset and no window: a MeshToolHost gives it
// the mesh, the history and the viewport.
public sealed class MeshModelingTools : PluginModuleRules
{
    protected override string ModuleName => "MeshModelingTools";

    protected override UnityMode Unity => UnityMode.On;

    // EditorViewport: a tool takes the input of a preview viewport. EditorBackend: the changes of a tool go to the history of the document.
    // CurveAssets: the color ramp of the weights. MeshOperations, DynamicMesh: what the tools run and edit. Localization, UiCore: the tool names and icons. MetaSchema and ObjectRuntime: the tool settings.
    protected override string[] PublicDependencies =>
    [
        "Core", "CurveAssets", "DynamicMesh", "MeshOperations", "EditorBackend", "EditorViewport", "Localization", "MetaSchema", "ObjectRuntime", "UiCore"
    ];

    // Animation: the bones of the mesh. Curves: the keys of the color ramp. EditorFramework: the lines a tool draws. Input: the keys that end a tool. ModuleLoader: the module entry. ObjectSerialization: the remembered settings of a tool. RenderData: the colors of the brush lines. Task: the background operations.
    protected override string[] PrivateDependencies => ["Animation", "Curves", "EditorFramework", "Input", "ModuleLoader", "ObjectSerialization", "RenderData", "Task"];
}
