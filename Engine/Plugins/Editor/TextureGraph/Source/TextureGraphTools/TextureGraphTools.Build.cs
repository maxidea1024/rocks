using Rocks.Build;
using Rocks.Build.Rules;

// Texture graph tools (Docs/Design/TextureGraph.ko.md chapters 4 to 6): the node graph domain "Texture" (schema, pin type table and node type
// table), its NodeTypeRegistry registration, the evaluator that computes the image of a node on the CPU and the conversion of an output
// image into the source of a Texture2D. Developer module: the texture graph editor and tool programs link it, runtime targets do not.
public sealed class TextureGraphTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "TextureGraphTools";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // TextureGraph: the pin value record. NodeGraph: documents, schema, registry and flattening. Texture: the source format and settings of
    // the written textures. Localization: the text of the problems.
    protected override string[] PublicDependencies => ["TextureGraph", "NodeGraph", "Texture", "Localization"];

    // Task: rows of an image run in parallel on the worker scheduler. ContentHashing: the node ids of a
    // graph that another graph runs. ObjectRuntime: the Texture2D type id of the texture pins.
    // Material: the type ids of the material pins.
    protected override string[] PrivateDependencies => ["ContentHashing", "Material", "ObjectRuntime", "Task"];
}
