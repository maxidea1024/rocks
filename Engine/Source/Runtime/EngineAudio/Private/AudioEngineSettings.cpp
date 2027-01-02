#include "AudioEngineSettingsInternal.h"
#include "VoiceChatSettings.h"

#include <Core/Move.h>
#include <Audio/AudioMixerTypes.h>
#include <Audio/AudioOutputRing.h>
#include <Audio/AudioStreamRing.h>
#include <Audio/AudioStreamService.h>
#include <AudioAssets/SoundClip.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/AudioSpatialization.h>

// `audio.*` CVar 정의다(3.35.10절). 부팅 값은 AudioEngineSubsystem::Initialize가 한 번 읽고, 볼륨은
// 프레임 끝(OnFrameEnd)에 설정 sync 뒤 값을 읽는다.
namespace rocks {

namespace engine_audio_detail {

constinit cvar::CVar<float> MasterVolumeVar =
    cvar::Var("audio.master.volume", 1.0f)
        .Help("Master output volume (linear). Applied at the next frame end.")
        .Range(0.0f, audio::MaxMasterGain);

// 분류별 사용자 볼륨(3.43.3절 — Rocks, UE에는 대응 기능이 없다). 사용자 설정 층에 저장한다.
constinit cvar::CVar<float> MusicVolumeVar =
    cvar::Var("audio.volume.music", 1.0f)
        .Help("User volume for sound categories marked Music. Read every frame.")
        .Range(0.0f, 1.0f)
        .UserSetting();

constinit cvar::CVar<float> EffectsVolumeVar =
    cvar::Var("audio.volume.effects", 1.0f)
        .Help("User volume for sound categories marked Effects. Read every frame.")
        .Range(0.0f, 1.0f)
        .UserSetting();

constinit cvar::CVar<float> DialogueVolumeVar =
    cvar::Var("audio.volume.dialogue", 1.0f)
        .Help("User volume for sound categories marked Dialogue. Read every frame.")
        .Range(0.0f, 1.0f)
        .UserSetting();

constinit cvar::CVar<float> InterfaceVolumeVar =
    cvar::Var("audio.volume.interface", 1.0f)
        .Help("User volume for sound categories marked Interface. Read every frame.")
        .Range(0.0f, 1.0f)
        .UserSetting();

constinit cvar::CVar<float> UnfocusedVolumeVar =
    cvar::Var("audio.unfocused.volume", 0.0f)
        .Help("Output volume multiplier while the application window is not in the foreground.")
        .Range(0.0f, 1.0f);

constinit cvar::CVar<int32> InterruptOtherAppsVar =
    cvar::Var("audio.otherapps.interrupt", int32{0})
        .Help("Sound of other apps on mobile platforms: 0 plays together with it, 1 stops it while "
              "the game is in the foreground.")
        .Range(0, 1);

constinit cvar::BootCVar<int32> MixerBlockFramesVar =
    cvar::Boot("audio.mixer.blockframes", int32{audio::DefaultMixBlockFrames})
        .Help("Mixer block size in frames: 64, 128, 256, 512 or 1024. Fixed after startup.")
        .Range(int32{audio::MinMixBlockFrames}, int32{audio::MaxMixBlockFrames});

constinit cvar::BootCVar<int32> MixerMaxBusesVar =
    cvar::Boot("audio.mixer.maxbuses", int32{audio::DefaultMaxBuses})
        .Help("Mixer bus slots including the master bus. Fixed after startup.")
        .Range(1, int32{audio::MaxMixerBuses} - 1);

constinit cvar::BootCVar<int32> MixerMaxEffectsVar =
    cvar::Boot("audio.mixer.maxeffects", int32{audio::DefaultMaxEffects})
        .Help("Mixer bus effect slots. Fixed after startup.")
        .Range(1, int32{audio::MaxMixerEffects} - 1);

// 소리마다 거는 효과다(3.72.2·3.72.3절). UE에는 칸 수와 꼬리 길이의 상한이 없다.
constinit cvar::BootCVar<int32> MixerMaxVoiceEffectsVar =
    cvar::Boot("audio.mixer.maxvoiceeffects", int32{audio::DefaultMaxVoiceEffects})
        .Help("Effect slots for the effect chains of playing sounds. Fixed after startup.")
        .Range(1, int32{audio::MaxMixerVoiceEffects});

constinit cvar::BootCVar<int32> VoiceMaxTailMsVar =
    cvar::Boot("audio.voice.maxtailms", DefaultVoiceMaxTailMs)
        .Help("Longest effect tail (milliseconds) played after a sound ends. Fixed after startup.")
        .Range(1, MaxVoiceMaxTailMs);

// UE au.DisableSourceEffects의 반대다.
constinit cvar::CVar<int32> VoiceEffectsVar =
    cvar::Var("audio.effects.voices", 1)
        .Help("0 plays new sounds without their effect chains. Read every frame.")
        .Range(0, 1);

// UE au.DisableQuadReverb·au.EnableReverbStereoFlipForQuad를 한 값으로 둔다(3.47.6절).
constinit cvar::BootCVar<int32> ReverbQuadVar =
    cvar::Boot("audio.reverb.quad", int32{1})
        .Help("Bus reverb output on layouts with rear channels: 0 front stereo only, 1 quad, 2 "
              "quad with the rear pair flipped. Fixed after startup.")
        .Range(0, 2);

// 실행 중 voice 상한(3.50.9절 AU9c — UE au.SetAudioChannelScaleCount·SetMaxChannelsScaled를 한
// 값으로, au.SetAudioChannelCount)과 품질 묶음이다.
constinit cvar::CVar<float> VoicesScaleVar =
    cvar::Var("audio.voices.scale", 1.0f)
        .Help("Scale of the active voice limit (0-1). The limit is at least one voice.")
        .Range(0.0f, 1.0f);

constinit cvar::CVar<int32> VoicesCountVar =
    cvar::Var("audio.voices.count", int32{0})
        .Help(
            "Active voice limit override (0 uses audio.voices.max). Never above audio.voices.max.")
        .Range(0, int32{MaxActiveVoicesSetting});

constinit cvar::CVarGroup AudioQualityGroup = cvar::Group("quality.audio", 3)
                                                  .Help("Audio scalability")
                                                  .Level(0, {{VoicesScaleVar, 0.5f}})
                                                  .Level(1, {{VoicesScaleVar, 0.75f}})
                                                  .Level(2, {{VoicesScaleVar, 1.0f}})
                                                  .Level(3, {{VoicesScaleVar, 1.0f}});

// 장치 교체(3.50.8절): 멈춘 콜백 기준(UE au.OverrunTimeoutMSec)과 Null로 간 뒤 실 장치를 다시
// 열어 보는 간격이다.
constinit cvar::CVar<int32> DeviceStallMsVar =
    cvar::Var("audio.device.stallms", int32{5000})
        .Help("Swap the output device when its callbacks stop for this many milliseconds.")
        .Range(500, 5000);

constinit cvar::CVar<int32> DeviceRetryMsVar =
    cvar::Var("audio.device.retryms", int32{2000})
        .Help("While on the Null output, retry opening a real output device every this many "
              "milliseconds.")
        .Range(500, 60000);

// 출력 채널 수다(3.50.3절 — 0이면 장치 기본 채널·위치로 레이아웃을 고른다). 장치를 열 때 읽는다.
constinit cvar::BootCVar<int32> OutputChannelsVar =
    cvar::Boot("audio.output.channels", int32{0})
        .Help("Output channels: 0 device default, or 1, 2, 4, 6 or 8 to force mono, stereo, quad, "
              "5.1 or 7.1. Fixed after startup.")
        .Range(0, int32{audio::MaxOutputChannels});

// 공간화 plugin 이름이다(3.55.2절 — UE 프로젝트 설정 SpatializationPlugin). plugin 모듈이
// AudioSpatializerRegistry에 등록한 이름이고, 빈 값이면 plugin 없이 연다. 장치를 열 때 읽는다.
constinit cvar::BootCVar<String> SpatializationPluginVar =
    cvar::Boot("audio.spatialization.plugin", "")
        .Help("Spatialization plugin name registered by a plugin module. Empty disables the "
              "plugin. Fixed after startup.");

// UE au.AllowReverbForMultichannelSources(3.48.3절)다.
constinit cvar::CVar<int32> ReverbMultichannelVar =
    cvar::Var("audio.reverb.multichannel", int32{1})
        .Help("Send sources with more than two channels to the reverb: 0 off, 1 on.")
        .Range(0, 1);

constinit cvar::BootCVar<int32> MixerBufferCountVar =
    cvar::Boot("audio.mixer.buffercount", 0)
        .Help("Output ring buffer count. 0 uses the computed count (at least 2). Fixed after "
              "startup.")
        .Range(0, int32{audio::MaxOutputBufferCount});

constinit cvar::BootCVar<int32> MixerSampleRateVar =
    cvar::Boot("audio.mixer.samplerate", 0)
        .Help("Requested mixer sample rate in Hz. 0 uses the device default. Fixed after startup.")
        .Range(0, int32{MaxMixerSampleRateSetting});

constinit cvar::BootCVar<int32> MaxVoicesVar =
    cvar::Boot("audio.voices.max", int32{DefaultMaxActiveVoices})
        .Help("Maximum number of real voices playing at once. New plays beyond it end with "
              "VoiceLimit. Fixed after startup.")
        .Range(1, int32{MaxActiveVoicesSetting});

constinit cvar::BootCVar<int32> StreamRingFramesVar =
    cvar::Boot("audio.stream.ringframes", int32{audio::StreamRingMinFrames})
        .Help("PCM ring size in frames for each streaming voice (Docs/Design/AudioSystem 3.40.3). "
              "Fixed after startup.")
        .Range(int32{audio::StreamRingMinFrames}, int32{audio::StreamRingMaxFrames});

static_assert(MixerVoiceHeadroomFactor == 2,
              "audio.stream.maxstreams help text says twice audio.voices.max");

constinit cvar::BootCVar<int32> StreamMaxStreamsVar =
    cvar::Boot("audio.stream.maxstreams", 0)
        .Help("Number of streaming decode slots. 0 uses twice audio.voices.max. Fixed after "
              "startup.")
        .Range(0, int32{audio::MaxStreamSlots});

// 8채널 링 넓은 풀 슬롯 수다(3.50.7절 — 2채널 초과 재생 전용).
constinit cvar::BootCVar<int32> StreamWideStreamsVar =
    cvar::Boot("audio.stream.widestreams", int32{audio::DefaultWideStreams})
        .Help("Number of 8-channel streaming decode slots for sounds with more than two channels. "
              "Fixed after startup.")
        .Range(0, int32{audio::MaxStreamSlots});

constinit cvar::BootCVar<int32> StreamCacheKilobytesVar =
    cvar::Boot("audio.stream.cachekb", DefaultStreamCacheKilobytes)
        .Help("Sidecar audio chunk cache size in kilobytes (Docs/Design/AudioSystem 3.46.4). "
              "Raised to hold two chunks per streaming slot. Fixed after startup.")
        .Range(1, MaxStreamCacheKilobytes);

constinit cvar::CVar<int32> StreamDefaultLoadingVar =
    cvar::Var("audio.stream.defaultloading",
              int32{static_cast<uint8>(SoundLoadingBehavior::LoadOnDemand)})
        .Help("Loading behavior used by sound clips set to Inherited: 1 RetainOnLoad, 2 "
              "PrimeOnLoad, 3 LoadOnDemand. Read when a clip is loaded.")
        .Range(int32{static_cast<uint8>(SoundLoadingBehavior::RetainOnLoad)},
               int32{static_cast<uint8>(SoundLoadingBehavior::LoadOnDemand)});

constinit cvar::CVar<float> ConcurrencyMinDistanceDeltaVar =
    cvar::Var("audio.concurrency.mindistancedelta", 0.0f)
        .Help("Distance in centimeters within which StopFarthest concurrency rules treat sounds as "
              "equally far. Read every frame.")
        .Range(0.0f, MaxAudioWorldDistance);

// focus 첫 갱신(3.42.5절, UE au.FocusData.InitializeFocusFactorOnFirstUpdate —
// ActiveSound.cpp:48–53).
constinit cvar::CVar<int32> FocusInitializeOnFirstUpdateVar =
    cvar::Var("audio.focus.initializeonfirstupdate", 1)
        .Help(
            "1 sets the listener focus factor straight to its target on a sound's first update; 0 "
            "interpolates from out of focus. Read every frame.")
        .Range(0, 1);

// 월드 표시(3.61.4절, UE Audio3dVisualize·au.3dVisualize.*)다. 벽 너머의 소리를 보이므로 치트다.
constinit cvar::CVar<int32> VisualizeVar =
    cvar::Var("audio.visualize", 0)
        .Help("1 draws playing sounds in the world. Read every frame.")
        .Range(0, 1)
        .Cheat();

constinit cvar::CVar<int32> VisualizeModeVar =
    cvar::Var("audio.visualize.mode", static_cast<int32>(AudioVisualizationMode::Volume))
        .Help("Sound color: 0 none, 1 volume, 2 volume in dB, 3 distance, 4 one color per "
              "playback, 5 occlusion.")
        .Range(static_cast<int32>(AudioVisualizationMode::Off),
               static_cast<int32>(AudioVisualizationMode::Occlusion))
        .Cheat();

constinit cvar::CVar<int32> VisualizeSourceVar =
    cvar::Var("audio.visualize.source", static_cast<int32>(AudioVisualizationSource::All))
        .Help("Sounds to draw: 0 all, 1 only sounds on components, 2 only the others.")
        .Range(static_cast<int32>(AudioVisualizationSource::All),
               static_cast<int32>(AudioVisualizationSource::Others))
        .Cheat();

constinit cvar::CVar<int32> VisualizeVirtualVar =
    cvar::Var("audio.visualize.virtual", 1)
        .Help("1 also draws virtual sounds as blue crosses.")
        .Range(0, 1)
        .Cheat();

constinit cvar::CVar<int32> VisualizeListenersVar = cvar::Var("audio.visualize.listeners", 0)
                                                        .Help("1 also draws the audio listener.")
                                                        .Range(0, 1)
                                                        .Cheat();

constinit cvar::CVar<int32> VisualizeAttenuationVar =
    cvar::Var("audio.visualize.attenuation", 0)
        .Help("1 also draws the attenuation shapes of playing sounds.")
        .Range(0, 1)
        .Cheat();

constinit cvar::CVar<int32> VisualizeReverbVar =
    cvar::Var("audio.visualize.reverb", 0)
        .Help("1 also draws reverb zones; the zone the listener is in is yellow.")
        .Range(0, 1)
        .Cheat();

// 차폐(3.42.7절, UE
// DefaultOcclusionCheckInterval·au.DisableOcclusion·au.EnableOcclusionFilterScale).
constinit cvar::CVar<float> OcclusionCheckIntervalVar =
    cvar::Var("audio.occlusion.checkinterval", OcclusionSettings{}.checkIntervalSeconds)
        .Help("Seconds between occlusion queries of a playing sound; below 0 queries only when the "
              "sound starts. Read every frame.")
        .Range(MinOcclusionCheckSeconds, MaxOcclusionCheckSeconds);

constinit cvar::CVar<int32> OcclusionDisableVar =
    cvar::Var("audio.occlusion.disable", 0)
        .Help("1 skips occlusion queries and treats every sound as unoccluded. Read every frame.")
        .Range(0, 1);

constinit cvar::CVar<int32> OcclusionFilterScaleVar =
    cvar::Var("audio.occlusion.filterscale", 0)
        .Help("1 scales the occlusion low-pass frequency by 0.25. Read every frame.")
        .Range(0, 1);

// 모듈레이션(3.53.7절, UE au.EnableAudioModulation·au.Modulation.ForceClampAllModulationValues·
// au.Concurrency.IncludeVolumeModulation).
constinit cvar::CVar<int32> ModulationEnabledVar =
    cvar::Var("audio.modulation.enable", 1)
        .Help("0 freezes modulators (generators, mixes, patches); destinations keep their last "
              "values. "
              "Read every frame.")
        .Range(0, 1);

constinit cvar::CVar<int32> ModulationForceClampVar =
    cvar::Var("audio.modulation.forceclamp", 0)
        .Help("1 clamps every control bus value to [0, 1] even when its parameter does not. Read "
              "every "
              "frame.")
        .Range(0, 1);

constinit cvar::CVar<int32> ConcurrencyIncludeVolumeModulationVar =
    cvar::Var("audio.concurrency.includevolumemodulation", 0)
        .Help(
            "Volume modulation in loudness estimates for concurrency and voice priority: 0 off, 1 "
            "one-shots only, 2 all sounds. Read every frame.")
        .Range(0, 2);

// 자막(3.59.3절, UE bSubtitlesEnabled)이다.
constinit cvar::CVar<int32> SubtitlesEnabledVar =
    cvar::Var("audio.subtitles.enabled", 1)
        .Help("1 shows subtitles, closed captions and audio descriptions; 0 hides them. Read "
              "every frame.")
        .Range(0, 1);

// 가상화(3.41.3절, UE au.VirtualLoops.* — AudioVirtualLoop.cpp:9–42, au.MaxWorldDistance).
constinit cvar::CVar<int32> VirtualEnabledVar =
    cvar::Var("audio.virtual.enabled", 1)
        .Help(
            "1 lets inaudible looping sounds become virtual (no voice, cursor keeps moving). Read "
            "every frame.")
        .Range(0, 1);

constinit cvar::CVar<int32> VirtualAllowPlayWhenSilentVar =
    cvar::Var("audio.virtual.allowplaywhensilent", 1)
        .Help("1 honors the PlayWhenSilent virtualization mode; 0 treats it as Restart. Read every "
              "frame.")
        .Range(0, 1);

constinit cvar::CVar<float> VirtualUpdateMinVar =
    cvar::Var("audio.virtual.updatemin", DefaultVirtualUpdateMinSeconds)
        .Help(
            "Shortest interval in seconds between audibility checks of a virtual sound. Read every "
            "frame.")
        .Range(0.0f, MaxVirtualUpdateSeconds);

constinit cvar::CVar<float> VirtualUpdateMaxVar =
    cvar::Var("audio.virtual.updatemax", DefaultVirtualUpdateMaxSeconds)
        .Help(
            "Longest interval in seconds between audibility checks of a virtual sound. Read every "
            "frame.")
        .Range(0.0f, MaxVirtualUpdateSeconds);

constinit cvar::CVar<float> VirtualPerfDistanceVar =
    cvar::Var("audio.virtual.perfdistance", DefaultVirtualPerfDistance)
        .Help(
            "Distance in centimeters beyond the audible range over which the check interval grows "
            "from updatemin to updatemax. Read every frame.")
        .Range(1.0f, MaxAudioWorldDistance);

constinit cvar::CVar<float> VirtualForceUpdateDistanceVar =
    cvar::Var("audio.virtual.forceupdatedistance", DefaultVirtualForceUpdateDistance)
        .Help("Listener movement in centimeters between frames that checks every virtual sound at "
              "once. Read every frame.")
        .Range(0.0f, MaxAudioWorldDistance);

constinit cvar::CVar<float> VirtualMaxWorldDistanceVar =
    cvar::Var("audio.virtual.maxworlddistance", MaxAudioWorldDistance)
        .Help("Sounds whose audible range reaches this distance in centimeters are always audible. "
              "Read every frame.")
        .Range(1.0f, MaxAudioWorldDistance);

// SoundGraph(3.57.5·3.57.8절).
constinit cvar::CVar<int32> GraphSeedVar =
    cvar::Var("audio.graph.seed", 0)
        .Help("Start of the sound graph seed stream (each graph playback without an explicit seed "
              "takes the next value). Changing it restarts the stream. Read every frame.")
        .Range(0, NumericLimits<int32>::Max());

constinit cvar::CVar<float> GraphBudgetPercentVar =
    cvar::Var("audio.graph.budgetpercent", DefaultGraphBudgetPercent)
        .Help("Sound graph block time budget in percent of the block duration. A playback over it "
              "for audio.graph.budgetblocks blocks in a row stops with an error. Read every "
              "frame.")
        .Range(0.0f, MaxGraphBudgetPercent);

constinit cvar::CVar<int32> GraphBudgetBlocksVar =
    cvar::Var("audio.graph.budgetblocks", static_cast<int32>(DefaultGraphBudgetBlocks))
        .Help("Consecutive sound graph blocks over budget that stop the playback (0 turns the "
              "budget off). Read every frame.")
        .Range(0, static_cast<int32>(MaxGraphBudgetBlocks));

GraphSettings GraphFromSettings() noexcept {
    GraphSettings settings;
    settings.seed = static_cast<uint64>(GraphSeedVar.Get());
    settings.budgetPercent = GraphBudgetPercentVar.Get();
    settings.budgetBlocks = static_cast<uint32>(GraphBudgetBlocksVar.Get());
    return settings;
}

AudioVisualizationSettings VisualizationFromSettings() noexcept {
    AudioVisualizationSettings settings;
    settings.enabled = VisualizeVar.Get() != 0;
    settings.mode = static_cast<AudioVisualizationMode>(VisualizeModeVar.Get());
    settings.source = static_cast<AudioVisualizationSource>(VisualizeSourceVar.Get());
    settings.virtualPlaybacks = VisualizeVirtualVar.Get() != 0;
    settings.listeners = VisualizeListenersVar.Get() != 0;
    settings.attenuation = VisualizeAttenuationVar.Get() != 0;
    settings.reverbZones = VisualizeReverbVar.Get() != 0;
    return settings;
}

VirtualizationSettings VirtualizationFromSettings() noexcept {
    VirtualizationSettings settings;
    settings.enabled = VirtualEnabledVar.Get() != 0;
    settings.allowPlayWhenSilent = VirtualAllowPlayWhenSilentVar.Get() != 0;
    settings.updateMinSeconds = VirtualUpdateMinVar.Get();
    settings.updateMaxSeconds = VirtualUpdateMaxVar.Get();
    settings.perfDistance = VirtualPerfDistanceVar.Get();
    settings.forceUpdateDistance = VirtualForceUpdateDistanceVar.Get();
    settings.maxWorldDistance = VirtualMaxWorldDistanceVar.Get();
    return settings;
}

} // namespace engine_audio_detail

Result<void> RegisterEngineAudioSettings(config::ConfigContext& context) noexcept {
    using namespace engine_audio_detail;
    auto registered = context.Register(
        MasterVolumeVar, UnfocusedVolumeVar, InterruptOtherAppsVar, MixerBlockFramesVar,
        MixerMaxBusesVar, MixerMaxEffectsVar, MixerMaxVoiceEffectsVar, VoiceMaxTailMsVar,
        VoiceEffectsVar, ReverbQuadVar, ReverbMultichannelVar, OutputChannelsVar,
        SpatializationPluginVar, DeviceStallMsVar, DeviceRetryMsVar, AudioDevicesCommand,
        AudioDeviceCommand, VoicesScaleVar, VoicesCountVar, AudioQualityGroup, AudioStatsCommand,
        AudioBeatClocksCommand, AudioModulationCommand, AudioSaveMixProfileCommand,
        AudioLoadMixProfileCommand, AudioSignalBusesCommand, AudioPlaybacksCommand,
        AudioPlaybackCommand, AudioBusesCommand, AudioCaptureCommand, AudioStopCaptureCommand,
        MixerBufferCountVar, MixerSampleRateVar, MaxVoicesVar, StreamRingFramesVar,
        StreamMaxStreamsVar, StreamWideStreamsVar, StreamCacheKilobytesVar, StreamDefaultLoadingVar,
        ConcurrencyMinDistanceDeltaVar, FocusInitializeOnFirstUpdateVar, MusicVolumeVar,
        EffectsVolumeVar, DialogueVolumeVar, InterfaceVolumeVar, OcclusionCheckIntervalVar,
        OcclusionDisableVar, OcclusionFilterScaleVar, VirtualEnabledVar,
        VirtualAllowPlayWhenSilentVar, VirtualUpdateMinVar, VirtualUpdateMaxVar,
        VirtualPerfDistanceVar, VirtualForceUpdateDistanceVar, VirtualMaxWorldDistanceVar,
        ModulationEnabledVar, ModulationForceClampVar, ConcurrencyIncludeVolumeModulationVar,
        GraphSeedVar, GraphBudgetPercentVar, GraphBudgetBlocksVar, SubtitlesEnabledVar,
        AudioGraphsCommand, AudioInputsCommand, AudioMuteCommand, AudioSoloCommand,
        AudioClearMutesCommand, VisualizeVar, VisualizeModeVar, VisualizeSourceVar,
        VisualizeVirtualVar, VisualizeListenersVar, VisualizeAttenuationVar, VisualizeReverbVar);
    return registered ? engine_audio_detail::RegisterVoiceSettings(context) : Move(registered);
}

uint32 ComputeEffectiveVoiceLimit(uint32 maxVoices, int32 count, float scale) noexcept {
    const uint32 ceiling = maxVoices < 1 ? 1u : maxVoices;
    const float clampedScale = !(scale > 0.0f) ? 0.0f : (scale > 1.0f ? 1.0f : scale);
    const uint32 base = count > 0 ? static_cast<uint32>(count) : ceiling;
    // UE와 같은 버림이다.
    const uint32 scaled = static_cast<uint32>(static_cast<float>(base) * clampedScale);
    return scaled < 1 ? 1u : (scaled > ceiling ? ceiling : scaled);
}

} // namespace rocks
