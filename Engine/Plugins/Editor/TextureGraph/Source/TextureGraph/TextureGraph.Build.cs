using Rocks.Build;
using Rocks.Build.Rules;

// Texture graph asset (Docs/Design/TextureGraph.ko.md section 3): the TextureGraph asset that holds the editor-only node graph document of
// the "Texture" domain, and the record struct of its input pin values. The graph is an authoring tool: it writes Texture2D assets in the
// editor, and the game reads only those textures. Runtime module: the asset type module list (AssetTypeSession AssetTypeModules) starts it.
public sealed class TextureGraph : EngineModuleRules
{
    protected override string ModuleName => "TextureGraph";

    // NodeGraph: the graph document and layout fields. AssetRuntime: the asset ids of Texture pin values.
    protected override string[] PublicDependencies => ["AssetRuntime", "NodeGraph"];
}
