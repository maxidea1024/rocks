using Rocks.Build;
using Rocks.Build.Rules;

// Shared editor half of world bodies (Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md section 11.2): the dependency classification of a
// body's soft uses (Hard, EditorOnly, Soft with caller rules for representative types kept Soft and the asset itself), the editor step that
// opens the Hard and EditorOnly targets in an editor package set, and the reference array replacement with restore that the save field
// callbacks use. Level and prefab editors build on it. Developer module: editors, cookers and tool programs link it.
public sealed class WorldBodyEditor : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "WorldBodyEditor";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // WorldBody for the soft use rows, AssetDatabase for the editor package set and the index, AssetRuntime for the asset diagnostics
    // and soft references, ObjectRuntime for the registry reference arrays.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "AssetRuntime", "AssetDatabase", "AssetNugget", "WorldBody"];
}
