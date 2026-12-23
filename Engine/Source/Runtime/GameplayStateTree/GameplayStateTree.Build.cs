using Rocks.Build;
using Rocks.Build.Rules;

// Gameplay state tree module (Docs/Design/StateTree chapter 12, SR6): the UE GameplayStateTree counterpart. It connects the StateTree module,
// which does not know the World, to actors: the object access that sees the World, the component schemas with their context data, the external
// data collector and the nodes that touch actors. Later stages add the components, asset loading and the AI tasks. Generated headers are
// <GameplayStateTree/**/*.generated.h>, module registration is rocks::generated::GameplayStateTree::RegisterModuleTypes (called by
// RegisterGameplayStateTreeTypes), and the identity spec is GameplayStateTree.rocksids.json.
public sealed class GameplayStateTree : EngineModuleRules
{
    protected override string ModuleName => "GameplayStateTree";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime and CoreTypeBindings: the reflected schemas, nodes and their instance data (Vec3d). World and Gameplay: actors, components,
    // pawns and AiController. StateTree: the asset, node and execution types.
    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "World", "Gameplay", "StateTree"];
}
