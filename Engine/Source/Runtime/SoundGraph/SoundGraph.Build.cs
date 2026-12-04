using Rocks.Build;
using Rocks.Build.Rules;

// SoundGraph runtime of the audio system (Docs/Design/AudioSystem section 3.57 AU10f): value types and trigger buffers, the immutable
// SoundGraphProgram and its builder, the node type table with the node operators, per-playback instances, the SoundGraphGenerator
// (an audio::AudioGenerator) and the program byte format. Runtime module: servers link it. Depends on AudioAssets for clip snapshots
// (Clip pins) and on Audio for the generator interface and DSP.
public sealed class SoundGraph : EngineModuleRules
{
    protected override string ModuleName => "SoundGraph";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Audio: generator interface, channel maps, linear resampler. AudioAssets: SoundPcm clip snapshots of Clip pins and the SoundSource
    // asset base of the SoundGraph asset. NodeGraph: the editor-only graph document field of the asset (section 3.57.18).
    protected override string[] PublicDependencies => ["Audio", "AudioAssets", "NodeGraph"];

    // ContentHashing: the program hash (Docs/Design/ContentHash.ko.md CH6).
    protected override string[] PrivateDependencies => ["ContentHashing"];
}
