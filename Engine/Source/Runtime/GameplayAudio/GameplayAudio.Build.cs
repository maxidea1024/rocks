using Rocks.Build;
using Rocks.Build.Rules;

// Joins the gameplay framework and the audio system (Docs/Design/AudioSystem section 3.64): the world subsystem that puts the view of the
// local player into the audio listener every frame, and the World object that Sparks calls. Kept apart so that Gameplay does not know
// EngineAudio and EngineAudio does not know Gameplay.
public sealed class GameplayAudio : EngineModuleRules
{
    protected override string ModuleName => "GameplayAudio";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ScriptWorld: the base of the World object that Sparks calls.
    protected override string[] PublicDependencies => ["ObjectRuntime", "World", "ScriptWorld"];

    // Gameplay: the player and its camera. EngineAudio: the listener and the voice chat (section 3.70.5). Engine: engine subsystem lookup.
    // ModuleLoader: the world subsystem catalog service.
    protected override string[] PrivateDependencies => ["Engine", "Gameplay", "EngineAudio", "ModuleLoader"];
}
