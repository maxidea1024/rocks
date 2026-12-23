using Rocks.Build;
using Rocks.Build.Rules;

// Property binding module (Docs/Design/AiRuntime section 14.9): the shared part of the UE PropertyBindingUtils counterpart. It decides whether one
// value can be copied into another, copies it (promotion, containers, references and property bag slots) and links a property bag member to a
// field of an object. It also holds the stored binding path segment (reflected), its resolution and the merge of parameter overrides. StateTree
// bindings, smart object parameters and the script nodes of StateTree and behavior trees use it. Module registration is
// rocks::generated::PropertyBinding::RegisterModuleTypes and the identity spec is PropertyBinding.rocksids.json.
public sealed class PropertyBinding : EngineModuleRules
{
    protected override string ModuleName => "PropertyBinding";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime: value locations, value operation tables, the property bag and object field access.
    protected override string[] PublicDependencies => ["ObjectRuntime"];
}
