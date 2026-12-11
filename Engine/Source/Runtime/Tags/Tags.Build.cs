using Rocks.Build;
using Rocks.Build.Rules;

// Hierarchical tag dictionary (Docs/Design/TagDictionary.ko.md): builds an immutable dictionary from JSON5 tag sources and C++
// tag declarations, gives dense runtime TagIds in name order, answers parent/child matching and keeps TagIdSet values with their
// ancestor closure. Engine layer module (Core stays a light foundation layer); World, InputActions and ScriptRuntime use it.
public sealed class Tags : EngineModuleRules
{
    protected override string ModuleName => "Tags";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime: the persisted Tag/TagSet reflection structs (Tags.rocksids.json).
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime"];

    // ContentHashing derives stable tag ids and the dictionary content hash; not seen by the public headers.
    protected override string[] PrivateDependencies => ["ContentHashing"];
}
