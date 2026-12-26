using Rocks.Build;
using Rocks.Build.Rules;

// World conditions module (Docs/Design/SmartObject chapter 2, CR47 SMO1): the UE WorldConditions counterpart. It holds condition expressions as
// asset subobjects, compiles them into an immutable WorldConditionTemplate and evaluates them with cached results. It does not know the World:
// the user of an expression passes the World and its subsystems as services. Generated headers are <WorldConditions/*.generated.h>, module
// registration is rocks::generated::WorldConditions::RegisterModuleTypes (called by RegisterWorldConditionsTypes), and the identity spec is
// WorldConditions.rocksids.json.
public sealed class WorldConditions : EngineModuleRules
{
    protected override string ModuleName => "WorldConditions";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime: the reflected condition, query and schema types and the registry the context data objects live in.
    protected override string[] PublicDependencies => ["ObjectRuntime"];
}
