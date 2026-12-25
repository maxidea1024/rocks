using Rocks.Build;
using Rocks.Build.Rules;

// WorldAudioTypes module (Docs/Design/AudioSystem section 3.63.11, stage AU11e): the audio settings types that both the World
// (WorldSettings defaultReverb and defaultAmbientZone) and EngineAudio (reverb zones and the per-World defaults) use. It stays small so
// the World does not see the audio and asset modules. Generated headers are <WorldAudioTypes/*.generated.h>, module registration is
// rocks::RegisterWorldAudioTypesTypes, and the identity spec is WorldAudioTypes.rocksids.json.
public sealed class WorldAudioTypes : EngineModuleRules
{
    protected override string ModuleName => "WorldAudioTypes";

    protected override UnityMode Unity => UnityMode.On;

    // Core: math and results. ObjectRuntime: reflection, module registration and the soft reference of the reverb preset.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime"];
}
