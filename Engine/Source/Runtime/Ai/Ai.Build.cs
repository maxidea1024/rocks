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
    // subtree injection tag (section 6.3). GameplayTasks: the AI tasks (AiTask, AiTaskMoveTo, section 7.7). Animation and AudioAssets: the
    // PlayAnimation clip reference and the PlaySound sound reference (section 8.21).
    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "AssetRuntime", "World", "Gameplay", "Tags", "GameplayTasks", "Animation", "AudioAssets"];

    // Not used by the public headers (Docs/Design/AiRuntime section 2.11): EngineAssets loads the default blackboard asset through the
    // ComponentAssetLoader, ObjectSerialization compares Struct key values by their struct Record bytes and ReflectionText describes them.
    // WorldIntegration and EngineAudio: the skeletal mesh clip playback and the attached sound that PlayAnimation and PlaySound drive
    // (section 8.21). PropertyBinding writes the per node values of a script node into the fields of its object (section 14.9).
    // GameplayDebugger: the debugger categories of this module (chapter 15).
    protected override string[] PrivateDependencies => ["EngineAssets", "ObjectSerialization", "ReflectionText", "WorldIntegration", "EngineAudio", "PropertyBinding", "GameplayDebugger", "Config"];
}
