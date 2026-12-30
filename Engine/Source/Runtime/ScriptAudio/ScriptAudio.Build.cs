using Rocks.Build;
using Rocks.Build.Rules;

// Sparks audio bridge (Docs/Design/ScriptRuntime/26-EI5f.ko.md sections 30.1 and 30.5): a script session extension that
// defines the `World.Audio` host functions (`Play2D`, `PlayAt`, `StartLoop`) and the `LoopHandle` held host value kind
// (`IsPlaying`, `Stop`, `Pause`, `Resume`, `IsPaused`, fade-stop on release) in the script runtime of one ScriptSession.
// Playback goes to the AudioWorldSubsystem of the bound World and sounds come from SoundSource assets held by the script
// asset bridge. Engine layer module.
public sealed class ScriptAudio : EngineModuleRules
{
    protected override string ModuleName => "ScriptAudio";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ScriptWorld for the session extension and the `World.Audio` object, ScriptRuntime and SparksVm for the host function types,
    // ScriptAssets and AssetRuntime for the sound asset values, EngineAudio and AudioAssets for playback and sound snapshots.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "SparksVm", "ScriptRuntime", "ScriptWorld", "ScriptAssets", "AssetRuntime", "EngineAudio", "AudioAssets", "World"];
}
