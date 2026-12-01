using Rocks.Build;
using Rocks.Build.Rules;

// Engine content hashing (Docs/Design/ContentHash.ko.md CH2·CH3): the incremental ContentHasher, file content hashing and the BLAKE3 hasher with its
// kernel selection (engine CPU detection plus a known-answer self-test of every SIMD kernel — CH10). The ContentHash value type lives in Core so
// reflection and formats need only Core; the calculator wraps the third-party Blake3 module, which only this module's sources see.
public sealed class ContentHashingRuntime : CoreModuleRules
{
    protected override string ModuleName => "ContentHashing";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core"];

    // The BLAKE3 library is visible only to this module's sources (Docs/Design/BuildTargets section 3.5 BS3a).
    protected override string[] PrivateDependencies => ["Blake3"];
}
