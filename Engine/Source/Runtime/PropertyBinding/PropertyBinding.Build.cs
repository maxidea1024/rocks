using Rocks.Build;
using Rocks.Build.Rules;

// Property binding module (Docs/Design/AiRuntime section 14.9): the shared part of the UE PropertyBindingUtils counterpart. It decides whether one
// value can be copied into another, copies it (promotion, containers, references and property bag slots) and links a property bag member to a
// field of an object. StateTree bindings and the script nodes of StateTree and behavior trees use it. It has no reflected types.
public sealed class PropertyBinding : EngineModuleRules
{
    protected override string ModuleName => "PropertyBinding";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime: value locations, value operation tables, the property bag and object field access.
    protected override string[] PublicDependencies => ["ObjectRuntime"];
}
