using Rocks.Build;
using Rocks.Build.Rules;

// Plant graph asset (Docs/Design/Foliage chapter 15): the PlantGraph asset with the node graph document of the "Plant" domain and the settings
// structs of its nodes. The graph is an authoring tool: it writes mesh and foliage assets in the editor, and a game never loads it. The module is
// Runtime with requiresEditorData, so only targets with editor data have it.
public sealed class PlantGraph : PluginModuleRules
{
    protected override string ModuleName => "PlantGraph";

    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime: reflection. AssetRuntime: the Asset base. CoreTypeBindings: reflection of the math fields. Curves: the curves of node
    // settings. Material: the bark of a Mesh Builder. Mesh: the leaf and obstacle meshes of a Grower. NodeGraph: the graph document and layout fields.
    // Texture: the height map of a Mesh Builder.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "AssetRuntime", "CoreTypeBindings", "Curves", "Material", "Mesh", "NodeGraph", "PropertyBinding", "Texture"];
}
