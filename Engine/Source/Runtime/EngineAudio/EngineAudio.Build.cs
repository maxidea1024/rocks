using Rocks.Build;
using Rocks.Build.Rules;

// Engine side of the audio system (Docs/Design/AudioSystem sections 3.8 and 3.35): AudioEngineSubsystem owns the output device and the
// control pipe, AudioWorldSubsystem and AudioComponent connect Worlds, and the sound asset classes (module AudioAssets) hand
// immutable shared PCM snapshots to the control side. Runtime module (not ClientOnly): servers link it so game
// code builds unchanged, and without a device every play request is Ignored (section 3.8.4). Device backends are found only through the
// AudioOutputBackendRegistry host service, so this module never depends on AudioMiniaudio. Generated headers are
// <EngineAudio/*.generated.h>, module registration is rocks::generated::EngineAudio::RegisterModuleTypes (called by RegisterEngineAudioTypes),
// and the identity spec is EngineAudio.rocksids.json.
public sealed class EngineAudio : EngineModuleRules
{
    protected override string ModuleName => "EngineAudio";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Engine and World: subsystems and the AudioComponent. AudioAssets: the sound asset classes and playback snapshots. Audio: mixer, device
    // and DSP.
    // SoundGraph: graph playback parameters (Docs/Design/AudioSystem section 3.57.6 AU10f4b) - the game side looks input names up in the
    // immutable program a playback holds.
    // VoiceChat: VoiceChatSubsystem joins the microphone, voice packets and playback (section 3.69.6).
    protected override string[] PublicDependencies => ["Engine", "World", "AudioAssets", "Audio", "SoundGraph", "WorldAudioTypes", "VoiceChat"];

    // Attenuation: the shape attenuation shared with the haptic effects (Docs/Design/InputActions section 10.2).
    // Task: the DedicatedLane that runs the control pipe. ModuleLoader: HostServices lookup of the backend registry and host options.
    // Config: the audio.* CVars. EngineAssets: the subsystem order key (audio initializes after and shuts down before the asset manager so the
    // chunk cache releases its streamed bulks first — Docs/Design/AudioSystem section 3.46.6). TraceCapture: the audio trace channel and
    // counters (section 3.49.2).
    protected override string[] PrivateDependencies => ["Attenuation", "Task", "ModuleLoader", "Config", "EngineAssets", "TraceCapture"];
}
