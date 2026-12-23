using Rocks.Build;
using Rocks.Build.Rules;

// Gameplay interaction module (Docs/Design/SmartObject chapter 6, CR47): the UE GameplayInteractionsModule counterpart. It runs the state tree
// written in a smart object definition on the actor that uses the slot: the behavior definition, the state tree schema with its context data,
// the runner, the state tree nodes that read and change slots, and the AI task, behavior tree task and EQS item that use a slot. Generated
// headers are <GameplayInteractions/*.generated.h>, module registration is rocks::generated::GameplayInteractions::RegisterModuleTypes (called by RegisterGameplayInteractionsTypes), and the identity spec is
// GameplayInteractions.rocksids.json.
public sealed class GameplayInteractions : EngineModuleRules
{
    protected override string ModuleName => "GameplayInteractions";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime: the reflected behavior, schema and context values. World: actors. SmartObjects: slots, claims and entrances. StateTree: the
    // tree reference, node and schema bases and execution types. GameplayStateTree: the World access of a running tree. Tags: tags and queries of the nodes.
    // Ai: the AI task, behavior tree task and EQS item bases. ScriptWorld: the base of the World object that Sparks calls. Gameplay: the AI
    // controller in the signatures of that object. WorldConditions: the base of the condition that a Sparks class answers.
    protected override string[] PublicDependencies => ["ObjectRuntime", "World", "SmartObjects", "StateTree", "GameplayStateTree", "Tags", "Ai", "ScriptWorld", "Gameplay", "WorldConditions"];

    // PropertyBinding: copies the inputs of a script condition to the fields of its object.
    protected override string[] PrivateDependencies => ["PropertyBinding"];
}
