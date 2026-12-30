using Rocks.Build;
using Rocks.Build.Rules;

// Ability cue module (Docs/Design/Abilities chapter 8, stage AB6): the counterpart of the UE gameplay cues. An AbilityCue asset says what a cue tag shows and
// plays. The Abilities module only sends the cues, so a dedicated server links Abilities without this module. Generated headers are
// <AbilityCues/*.generated.h>, module registration is rocks::generated::AbilityCues::RegisterModuleTypes (called by RegisterAbilityCuesTypes), and the
// identity spec is AbilityCues.rocksids.json.
public sealed class AbilityCues : EngineModuleRules
{
    protected override string ModuleName => "AbilityCues";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetRuntime: the cue asset. Tags: the tag a cue answers to and the tags it asks of its target. Abilities: the cue events and their parameters.
    // World: AbilityCueSubsystem (section 8.5). AudioAssets, InputActions, Plume: the sounds, haptics and effects the cue elements refer to.
    // Gameplay: the camera shake a cue element holds.
    protected override string[] PublicDependencies => ["Abilities", "AssetRuntime", "AudioAssets", "Gameplay", "InputActions", "ObjectRuntime", "Plume", "Tags", "World"];

    // Collision: the physical surface numbers. Config: game.abilities.cue_max_delay_ms. EngineAssets: the asset manager the cues are read with.
    // Audio, EngineAudio, EnginePlume: the sound and effect elements play through the world subsystems.
    protected override string[] PrivateDependencies => ["Audio", "Collision", "Config", "EngineAssets", "EngineAudio", "EnginePlume"];
}
