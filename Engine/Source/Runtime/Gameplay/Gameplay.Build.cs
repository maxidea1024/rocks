using Rocks.Build;
using Rocks.Build.Rules;

// Gameplay framework (Docs/Design/EngineRuntime sections 18-21): GameInstance, LocalPlayer, their subsystems and the GameInstanceClient
// that implements the Engine's EngineClient extension point. Later stages add GameDirector, GameState, PlayerState, Controller, Pawn and
// CameraDirector (S11, S12). GameInstance and LocalPlayer are reflection classes in the engine registry; generated headers are
// <Gameplay/<Type>.generated.h>, module registration is rocks::generated::Gameplay::RegisterModuleTypes (called by RegisterGameplayTypes),
// and the identity spec is Gameplay.rocksids.json.
public sealed class Gameplay : EngineModuleRules
{
    protected override string ModuleName => "Gameplay";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Input: a LocalPlayer reads the host's frame input state (section 18.4).
    // InputActions: PlayerController owns the per-player action evaluator and the action bindings (Docs/Design/InputActions
    // section 5.1).
    // AssetRuntime: PlayerController holds the leases of the input context assets it applied (Docs/Design/InputActions section 5.4).
    // GameplayTasks: AiController is a gameplay task owner and adds a GameplayTasksComponent to its pawn (Docs/Design/AiRuntime
    // section 7.6).
    // Attenuation: the attenuation values of HapticComponent (Docs/Design/InputActions section 10.3).
    protected override string[] PublicDependencies => ["Engine", "World", "Input", "InputActions", "AssetRuntime", "GameplayTasks", "Attenuation"];

    // LevelAssets: BuildGameStartConfig reads MapsSettings (Docs/Design/EngineRuntime section 40, ERD136). LevelAssets does not depend
    // on Gameplay, so there is no cycle.
    // Tags: FindTagOwner finds the object that keeps the tags of an actor (Docs/Design/Abilities section 2.7).
    // EngineAssets: HapticComponent loads its effect and attenuation with ComponentAssetLoader.
    protected override string[] PrivateDependencies => ["LevelAssets", "Tags", "EngineAssets"];
}
