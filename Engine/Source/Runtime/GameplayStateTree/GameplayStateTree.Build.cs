using Rocks.Build;
using Rocks.Build.Rules;

// Gameplay state tree module (Docs/Design/StateTree chapter 12, SR6): the UE GameplayStateTree counterpart. It connects the StateTree module,
// which does not know the World, to actors: the object access that sees the World, the component schemas with their context data, the external
// data collector and the nodes that touch actors. It also has the components that run a tree on an actor, load its asset, the AI tasks, and the nodes driven by Sparks classes (chapter 13). Generated headers are
// <GameplayStateTree/**/*.generated.h>, module registration is rocks::generated::GameplayStateTree::RegisterModuleTypes (called by
// RegisterGameplayStateTreeTypes), and the identity spec is GameplayStateTree.rocksids.json.
public sealed class GameplayStateTree : EngineModuleRules
{
    protected override string ModuleName => "GameplayStateTree";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime and CoreTypeBindings: the reflected schemas, nodes and their instance data (Vec3d). World and Gameplay: actors, components,
    // pawns, AiController and BrainComponent. GameplayTasks: the component is a gameplay task owner. StateTree: the asset, node and execution types.
    // Ai: the move and query nodes hold AI move defaults and environment query parameters.
    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "World", "Gameplay", "GameplayTasks", "Ai", "StateTree"];

    protected override string[] PrivateDependencies => ["AssetRuntime", "EngineAssets", "PropertyBinding"];
}
