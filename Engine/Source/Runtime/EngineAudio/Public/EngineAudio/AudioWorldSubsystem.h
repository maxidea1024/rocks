#pragma once

#include <AudioAssets/ReverbPreset.h>
#include <EngineAudio/ReverbZone.h>
#include <Core/Math/RandomStream.h>
#include <Core/TypeKey.h>
#include <EngineAudio/AudioListenerPlace.h>
#include <EngineAudio/AudioOcclusionQuery.h>
#include <EngineAudio/AudioPlayback.h>
#include <EngineAudio/SoundAttachOptions.h>
#include <EngineAudio/SoundGraphArgument.h>
#include <AudioAssets/SoundSourceRef.h>
#include <World/Debug/DebugTextSource.h>
#include <World/World.h>
#include <WorldAudioTypes/ZoneInteriorSettings.h>

// World 하나의 오디오 scene이다(Docs/Design/AudioSystem 3.8·3.35.7절, UE UWorld의 AudioDevice 연결·
// UGameplayStatics::PlaySoundAtLocation 대응). 엔진 쪽 AudioEngineSubsystem에 scene을 잡아 두고, 그
// World의 재생·리스너·emitter를 그 scene으로 보낸다. World가 끝나면(OnWorldEndPlay 또는
// Deinitialize 중 먼저) scene을 놓아 그 World 재생을 모두 끝낸다(맵 교체·Tryout Stop의 정리 계약).
//
// 호스트가 World Subsystem 목록에 넣는다:
//   config.worldSubsystems.TryPushBack(AudioWorldSubsystem::Type());
// 엔진 목록에 AudioEngineSubsystemType()도 있어야 한다. 없으면 모든 재생이 빈 handle이다.
//
// 사용 예:
//   auto* audio = world.GetSubsystem<AudioWorldSubsystem>();
//   (void)audio->PlayAt(footstep, hitLocation);
//
// 스레드: World의 게임 스레드 전용이다.
namespace rocks {

class AudioEngineSubsystem;
struct ComponentAssetReady;

class ROCKS_ENGINEAUDIO_API AudioWorldSubsystem final : public WorldSubsystem,
                                                        public DebugTextSource {
public:
    explicit AudioWorldSubsystem(Allocator& allocator) noexcept;
    ~AudioWorldSubsystem() override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "Audio", 기본 생성 판정 — Game·Editor·Tryout).
    // DebugTextSubsystem이 목록에 있으면 그 뒤에 초기화한다.
    static WorldSubsystemType Type() noexcept;

    // 엔진 쪽을 찾아 scene을 잡는다. 엔진 쪽이 없어도 성공한다(재생은 빈 handle).
    Result<void> Initialize(World& world) noexcept override;
    void OnWorldEndPlay(World& world) noexcept override;
    // 켠 월드 표시의 글자다(AudioVisualization.cpp — 3.61.8절). DebugTextSubsystem이 view마다
    // 부른다.
    void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override;
    // World pause를 scene 일시정지로 넘긴다(3.44.1절 — pause 중에도 tick한다, 단일 스텝 frame은
    // 일시정지가 아니다).
    bool IsTickable() const noexcept override {
        return true;
    }

    bool TickWhenPaused() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;
    // 편집 World처럼 OnWorldEndPlay가 없는 World도 여기서 scene을 놓는다. 바깥 조회 창은 닫혀
    // 있으므로 Initialize에서 보관한 포인터를 쓴다(엔진 Subsystem은 모든 World보다 오래 산다
    // — 3.35.7절).
    void Deinitialize(World& world) noexcept override;

    // 이 World 소유 재생이다. 오류는 AudioEngineSubsystem::Play2D와 같다. 엔진 오디오가 없으면 빈
    // handle(Status는 Finished)을 성공으로 돌려주고, scene이 끝났으면 Ignored handle이다.
    // - Play2D: 감쇠 없는 2D.
    // - PlayAt: 고정 world 위치(cm). options.attenuation도 사운드의 감쇠도 없으면 2D다.
    // - PlayAttached: emitter(AudioComponent)를 따라간다.
    Result<PlaybackHandle> Play2D(const SoundSourceRef& sound, PlayOptions options = {}) noexcept;
    Result<PlaybackHandle> PlayAt(const SoundSourceRef& sound, const Vec3d& position,
                                  PlayOptions options = {}) noexcept;
    // 회전(UE PlaySoundAtLocation의 Rotation — 상자·캡슐·원뿔 감쇠 축)을 함께 준다.
    Result<PlaybackHandle> PlayAt(const SoundSourceRef& sound, const Vec3d& position,
                                  const Quatd& rotation, PlayOptions options = {}) noexcept;
    Result<PlaybackHandle> PlayAttached(AudioEmitterId emitter, const SoundSourceRef& sound,
                                        PlayOptions options = {}) noexcept;

    // attachTo(SceneComponent)에 붙은 AudioComponent를 만들어 sound를 재생한다(UE
    // UGameplayStatics::SpawnSoundAttached — Docs/Design/AudioSystem 3.35.8절). component는
    // attachTo의 소유 Actor에 더하고 상대 변환 항등으로 붙이며, autoDestroy라 재생이 끝나면
    // 사라진다. 돌려주는 값은 component handle이다.
    //
    // 사용 예:
    //   auto spawned = audio->SpawnSoundAttached(pawnRoot, footstep);
    //
    // options로 소켓, 시작할 자리, 음량과 음높이를 정한다.
    //
    // 오류: 빈 사운드·attachTo가 이 World의 살아 있는 SceneComponent가 아님·범위를 벗어난 음량과
    // 음높이·쓸 수 없는 자리 InvalidArgument,
    // AddComponent·붙이기·Play 오류(더한 component는 파괴한다), 엔진 오디오가 없어 재생 handle이
    // 비면 NotReady(component를 파괴한다 — UE는 장치가 없으면 null).
    Result<ObjectHandle> SpawnSoundAttached(ObjectHandle attachTo, const SoundSourceRef& sound,
                                            const SoundAttachOptions& options = {}) noexcept;

    // 이 World 소유 준비 티켓이다(AudioEngineSubsystem::PreparePlayback — World가 사라지면 해제되고
    // Query는 Cancelled다, 3.46.11절). 엔진 오디오가 없으면 빈 티켓(IsValid() 거짓 — 호출자가 먼저
    // 본다)을 성공으로 준다. Query·ReleaseReadyTicket은 AudioEngineSubsystem에서 부른다.
    Result<AudioReadyTicket>
    PreparePlayback(const SoundSourceRef& sound, uint32 startFrame, uint32 preRollFrames,
                    uint64 deadlineMixFrame = audio::UnsetMixFrame) noexcept;

    // AudioEngineSubsystem의 같은 이름 함수와 같되 이 World 소유 재생만 다룬다(다른 World·엔진 소유
    // handle은 낡은 handle처럼 아무 일도 하지 않고 Status는 Finished). 엔진 오디오가 없으면 성공(할
    // 일 없음)이다.
    Result<void> Stop(PlaybackHandle handle,
                      uint32 fadeFrames = audio::DefaultStopFadeFrames) noexcept;
    Result<void> SetParameter(PlaybackHandle handle, PlaybackParameter parameter, float value,
                              uint32 rampFrames = audio::DefaultParamRampFrames) noexcept;
    // 이 World 재생의 재생별 일시정지다(AudioEngineSubsystem::SetPlaybackPaused — 3.58.1절). World
    // 전체는 SetPaused다.
    Result<void> SetPlaybackPaused(PlaybackHandle handle, bool paused) noexcept;
    bool IsPlaybackPaused(PlaybackHandle handle) const noexcept;
    // 이 World 재생의 감쇠를 바꾼다(AudioEngineSubsystem::SetPlaybackAttenuation — 3.63.5절).
    Result<void> SetPlaybackAttenuation(PlaybackHandle handle,
                                        SoundAttenuationRef attenuation) noexcept;
    // 이 World 재생의 SoundGraph 파라미터다(AudioEngineSubsystem의 같은 이름 함수 — 3.63.15절).
    Result<void> SetParameterValue(PlaybackHandle handle, StringView name,
                                   const SoundGraphArgument& argument) noexcept;
    Result<void> TriggerParameter(PlaybackHandle handle, StringView name) noexcept;
    // 이 World 재생의 페이드다(AudioEngineSubsystem의 같은 이름 함수 — 3.63.7절).
    Result<void> AdjustPlaybackVolume(PlaybackHandle handle, const PlayFade& fade) noexcept;
    Result<void> FadeOutPlayback(PlaybackHandle handle, const PlayFade& fade) noexcept;
    // 이 World 재생의 버스 send다(AudioEngineSubsystem::SetBusSend — 3.45.9절).
    Result<void> SetBusSend(PlaybackHandle handle, const MixBusRef& bus, float level) noexcept;
    // 이 World 재생의 신호 버스 send다(AudioEngineSubsystem::SetSignalBusSend — 3.54.4절).
    Result<void> SetSignalBusSend(PlaybackHandle handle, audio::AudioSignalStage stage,
                                  const SignalBusTarget& bus, float level) noexcept;
    // 이 World 재생의 모듈레이션 routing이다(AudioEngineSubsystem::SetModulationRouting 등
    // — 3.53.4절).
    Result<void> SetModulationRouting(PlaybackHandle handle, audio::ControlDestination destination,
                                      Span<const ControlModulatorRef> modulators,
                                      ModulationRouting routing) noexcept;
    Result<void> AddModulationRouting(PlaybackHandle handle, audio::ControlDestination destination,
                                      Span<const ControlModulatorRef> modulators) noexcept;
    Result<void> RemoveModulationRouting(PlaybackHandle handle,
                                         audio::ControlDestination destination,
                                         Span<const ControlModulatorRef> modulators) noexcept;
    PlaybackStatus Status(PlaybackHandle handle) const noexcept;

    // 주 리스너다. 로컬 플레이어가 있는 World에서는 PlayerListenerSubsystem(GameplayAudio)이
    // 프레임마다 플레이어의 시점을 넣으므로 게임이 부르지 않는다(3.64절). 그 밖에는 게임이나
    // 호스트가 넣는다. 넣지 않으면 원점·항등 회전이다.
    void SetListener(const Vec3d& position, const Quatd& rotation) noexcept;
    // 거리를 잴 자리를 리스너와 따로 정한다(AudioEngineSubsystem::SetSceneListenerAttenuation과
    // 같다 — 3.64.5절). 비우면 리스너 위치에서 잰다.
    void SetListenerAttenuationPosition(const Optional<Vec3d>& position) noexcept;
    // 지금 넣어 둔 리스너다. 엔진 오디오가 없으면 기본값이다.
    AudioListenerPlace Listener() const noexcept;

    // emitter 등록·이동·해제다(AudioComponent가 부른다). 오류는 AudioEngineSubsystem과 같고, 엔진
    // 오디오가 없거나 scene이 끝났으면 InvalidArgument다.
    Result<AudioEmitterId> RegisterEmitter(const Vec3d& position,
                                           const Quatd& rotation = Quatd::Identity()) noexcept;
    void UpdateEmitter(AudioEmitterId emitter, const Vec3d& position,
                       const Quatd& rotation = Quatd::Identity()) noexcept;
    void UnregisterEmitter(AudioEmitterId emitter) noexcept;

    // 이 World의 차폐 질의 공급자다(3.42.7절 — nullptr이면 차폐되지 않음). 수명은 호출자 책임이고
    // World 해제(scene 해제)가 놓는다.
    void SetOcclusionQuery(AudioOcclusionQuery* query) noexcept;

    // World 설정(WorldSettings의 defaultReverb·defaultAmbientZone·defaultBaseSoundMix — 3.63.11절
    // AU11e)은 프레임마다 스스로 읽어 바뀐 것만 건다. 아래 세 함수로 건 값은 그 설정이 다시 바뀔
    // 때까지 남는다.

    // 이 World의 base 믹스다(UE WorldSettings::DefaultBaseSoundMix — 3.43.5절). 지금 base로 걸고,
    // World가 끝나면 엔진 기본 base 믹스로 돌아간다. 오류는 AudioEngineSubsystem::SetBaseMix와
    // 같다.
    Result<void> SetBaseMix(const MixSnapshotRef& mix) noexcept;

    // 이 World의 기본 리버브다(UE WorldSettings::DefaultReverbSettings — 3.48.3절). 켠 리버브가
    // 없을 때 쓰인다(AU7h2부터 리스너가 영역 밖일 때). 다른 World에는 닿지 않는다. 오류는
    // AudioEngineSubsystem::SetSceneDefaultReverb와 같다.
    Result<void> SetDefaultReverb(const ReverbSettingsValue& settings) noexcept;

    // 이 World scene의 리버브 영역이다(AudioEngineSubsystem::RegisterReverbZone 등과 같다 —
    // ReverbZoneComponent가 부른다). 엔진이 없으면 등록은 InvalidArgument, 나머지는 무시다.
    Result<uint64> RegisterReverbZone(const VolumeShape& shape,
                                      const ReverbZoneValue& value) noexcept;
    void UpdateReverbZoneShape(uint64 zone, const VolumeShape& shape) noexcept;
    Result<void> UpdateReverbZone(uint64 zone, const ReverbZoneValue& value) noexcept;
    void UnregisterReverbZone(uint64 zone) noexcept;
    // 이 World의 영역 밖 안팎 설정이다(UE WorldSettings::DefaultAmbientZoneSettings).
    Result<void> SetDefaultInteriorSettings(const ZoneInteriorSettings& settings) noexcept;

    // 이 World에서 소리의 무작위 값을 뽑는 난수의 seed다(3.63.15절). 부르지 않으면 늘 같은 seed로
    // 시작해, 재생 차례가 같으면 결과도 같다. 예: audio->SetRandomSeed(sessionSeed).
    void SetRandomSeed(uint64 seed) noexcept {
        random_.Seed(seed);
    }

    // 두 값 사이에서 하나를 뽑는다(차례는 상관없고, 같으면 그 값이다). 값은 유한해야 한다.
    float RandomBetween(float first, float second) noexcept {
        return first == second ? first : first + (second - first) * random_.NextFloat01();
    }

    // 이 World scene의 코드 일시정지다(AudioEngineSubsystem::SetScenePaused와 같다 — World pause와
    // OR). 엔진 오디오가 없으면 성공(할 일 없음)이다.
    Result<void> SetPaused(bool paused) noexcept;

    // 이 World의 scene이다(놓은 뒤·엔진 오디오 없음이면 무효 id).
    AudioSceneId Scene() const noexcept {
        return scene_;
    }

    // 이 World의 재생을 맡은 엔진 오디오다(없는 실행이면 null). World가 끝나는 동안에도
    // Deinitialize까지 같은 값이다 — 재생 함수가 쓰는 것과 같으므로 에셋을 준비하는 코드는
    // GetEngineSubsystem으로 다시 찾지 않고 이것을 쓴다.
    //
    // 사용 예:
    //   if (AudioEngineSubsystem* engine = audio->EngineAudio()) {
    //       sound = engine->MakeLoadedPlayable(assets, lease, allocator);
    //   }
    AudioEngineSubsystem* EngineAudio() const noexcept {
        return engine_;
    }

private:
    void ReleaseScene() noexcept;
    // World 설정을 거는 부분이다(AudioWorldSettings.cpp — 3.63.11절).
    void UpdateWorldSettings(World& world) noexcept;
    void SyncWorldSettings() noexcept;
    void ReleaseWorldSettingsAssets(World& world) noexcept;
    void ApplyWorldReverb() noexcept;
    void ApplyWorldMix(World& world) noexcept;
    static void OnWorldReverbReady(const ComponentAssetReady& ready) noexcept;
    static void OnWorldMixReady(const ComponentAssetReady& ready) noexcept;
    // 월드 표시다(AudioVisualization.cpp — 3.61.4절). audio.visualize가 켜진 동안 들여다보기를 쥐고
    // 프레임마다 이 scene의 것만 그린다.
    void Visualize(World& world) noexcept;
    void StopVisualizing() noexcept;

    AudioEngineSubsystem* engine_ = nullptr;
    // Initialize가 받은 World다(SpawnSoundAttached — Deinitialize가 비운다).
    World* world_ = nullptr;
    // 이 World가 base 믹스를 바꿨다(끝날 때 엔진 기본으로 되돌린다).
    bool changedBaseMix_ = false;
    bool visualizing_ = false;
    // 소리의 무작위 음량과 피치를 뽑는다.
    RandomStream random_ = RandomStream(0);
    AudioSceneId scene_;

    // 마지막으로 읽은 World 설정이다.
    struct WorldAudioValues {
        bool applyReverb = false;
        float reverbVolume = 0.0f;
        float reverbFadeTime = 0.0f;
        AssetId reverbPreset;
        AssetId baseMix;
        ZoneInteriorSettings ambientZone;

        bool operator==(const WorldAudioValues&) const noexcept = default;
    };

    // 값을 읽은 WorldSettings Actor다(null이면 아직 읽지 않았다). 에셋 요청의 키다.
    ObjectHandle settingsActor_;
    WorldAudioValues settings_;
    // 준비된 에셋의 값과, 읽는 중인지다.
    Optional<ReverbPresetValue> settingsPreset_;
    MixSnapshotRef settingsMix_;
    bool settingsPresetLoading_ = false;
    bool settingsMixLoading_ = false;
    // 코드가 건 값이 설정보다 새것인지다. 늦게 끝난 로드가 덮지 않는다.
    bool codeReverb_ = false;
    bool codeMix_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::AudioWorldSubsystem, ROCKS_ENGINEAUDIO_API)
