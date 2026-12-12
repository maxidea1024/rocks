using Rocks.Build;
using Rocks.Build.Rules;

// AI runtime module (Docs/Design/AiRuntime, CR31): the UE AIModule counterpart. AI1 is the blackboard: key kinds and their settings,
// the BlackboardData asset, the immutable runtime copy BlackboardLayout, BlackboardComponent (values, observers, synchronized keys), the
// key selector and the AiSystem world subsystem. Later stages add the behavior tree, AI tasks and perception. Generated headers are
// <Ai/**/*.generated.h>, module registration is rocks::generated::Ai::RegisterModuleTypes (called by RegisterAiTypes), and the identity
// spec is Ai.rocksids.json.
public sealed class Ai : EngineModuleRules
{
    protected override string ModuleName => "Ai";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // World: components and the world subsystem. Gameplay: AiController and BrainComponent (the blackboard sync decision, section 2.5).
    // AssetRuntime: the BlackboardData asset base. CoreTypeBindings: the reflected Vec3d and Rotator key defaults. Tags: the dynamic
    // subtree injection tag (section 6.3). GameplayTasks: the AI tasks (AiTask, AiTaskMoveTo, section 7.7).
    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "AssetRuntime", "World", "Gameplay", "Tags", "GameplayTasks"];

    // Not used by the public headers (Docs/Design/AiRuntime section 2.11): EngineAssets loads the default blackboard asset through the
    // ComponentAssetLoader, ObjectSerialization compares Struct key values by their struct Record bytes and ReflectionText describes them.
    protected override string[] PrivateDependencies => ["EngineAssets", "ObjectSerialization", "ReflectionText"];
}
