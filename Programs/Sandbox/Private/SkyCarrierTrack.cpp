#include "SkyCarrierTrack.h"

#include "SkyCarrierCourse.h"
#include "SkyCarrierGlidePath.h"
#include "SkyCarrierRadio.h"
#include "SkyCarrierTour.h"

#include <AssetRuntime/AssetManager.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <Platform/PlatformMath.h>
#include <World/World.h>

namespace sandbox {

namespace {

inline constexpr rocks::LogCategory LogSkyCarrierTrack{"Sandbox.SkyCarrierTrack"};

// 동기 로드 위치 이름이다(AssetManager::LoadBlocking site).
constexpr const char TrackLoadSite[] = "Sky carrier track";
// 기관 소리와 종소리가 묻히지 않는 음량이다.
constexpr float MusicVolume = 0.5f;
// 활공 곡의 음량이다. 관현악 녹음은 배경음악보다 4 LU 작다.
constexpr float GlideVolume = 0.8f;
// 활공이 시작할 때 배경음악이 잦아드는 시간, 활공 곡이 떠오르는 시간과 끝에서 사라지는
// 시간(초)이다.
constexpr double MusicFadeSeconds = 4.0;
constexpr double GlideRiseSeconds = 1.5;
constexpr double GlideFadeSeconds = 2.0;
// 링을 뚫는 순간 줄이는 몫과 되돌아오는 빠르기(초)다. 굉음이 앞으로 나오되 곡의 박자는 끊기지
// 않는다.
constexpr double RingDuck = 0.28;
constexpr double RingDuckDecay = 0.18;
// 무전이 들리는 동안 곡을 줄이는 몫이다.
constexpr double MusicRadioDuck = 0.55;
constexpr float VolumeTolerance = 0.002f;
constexpr double FadeInSeconds = 0.05;
// 곡의 위치가 이보다 많이 뒤로 가면 다시 튼다(초).
constexpr double JumpBack = 1.0;
// 투어와 곡이 이만큼 어긋나면 다시 맞추되(초), 이 간격(초)보다 자주 하지 않는다.
constexpr double DriftLimit = 0.15;
constexpr double RealignInterval = 5.0;

// 스트림이 제때 오지 않아 무음으로 낸 frame 수(누계)다.
rocks::uint64 StarvedFrames(rocks::AudioEngineSubsystem& engine) noexcept {
    rocks::audio::AudioOutputDevice* device = engine.Device();
    return device != nullptr ? device->Mixer().CountersSnapshot().streamStarvedFrames : 0;
}

rocks::StringView NameOf(SkyCarrierTrackKind kind) noexcept {
    switch (kind) {
    case SkyCarrierTrackKind::Music:
        return "music";
    case SkyCarrierTrackKind::Glide:
        return "glide music";
    case SkyCarrierTrackKind::Radio:
        return "radio";
    }

    return "sound";
}

// 투어 시각이 활공 안이면 활공이 시작한 뒤의 초이고, 아니면 음수다.
double GlideSecondsAt(double tour) noexcept {
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    return tour >= 0.0 && SkyCarrierTourSortieAt(tour, leg, legSeconds) &&
                   leg == SkyCarrierSortieLeg::Glide
               ? legSeconds
               : -1.0;
}

// 0에서 1로 부드럽게 간다.
double Smooth(double share) noexcept {
    const double at = rocks::math::Clamp(share, 0.0, 1.0);
    return at * at * (3.0 - 2.0 * at);
}

} // namespace

SkyCarrierTrack::SkyCarrierTrack(rocks::Allocator& allocator) noexcept
    : Actor(allocator), allocator_(allocator) {
    PrimaryTick().tick = true;
    PrimaryTick().phase = rocks::TickPhase::PreRender;
}

void SkyCarrierTrack::OnStart() noexcept {
    const auto* audio = GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>();
    auto* engine = rocks::GetEngineSubsystem<rocks::AudioEngineSubsystem>(GetWorld());
    auto* assets = rocks::GetEngineSubsystem<rocks::EngineAssetsSubsystem>(GetWorld());
    if (clip_.IsNull() || audio == nullptr || !audio->Scene().IsValid() || engine == nullptr ||
        assets == nullptr) {
        return;
    }

    rocks::AssetRequest request;
    request.id = clip_;
    request.expectedType = rocks::GeneratedType<rocks::SoundClip>::Id();
    // 곡의 앞 청크와 메타데이터만 읽는다. 나머지는 재생하면서 읽는다.
    auto lease = assets->Manager().LoadBlocking(request, TrackLoadSite);
    if (!lease) {
        Fail("load", lease.Error());
        return;
    }

    auto sound = engine->MakeLoadedPlayable(assets->Manager(), lease.Value(), allocator_);
    if (!sound) {
        Fail("prepare", sound.Error());
        return;
    }

    sound_ = rocks::Move(sound.Value());
    const rocks::SoundPlayable& playable = *sound_.Get();
    rocks::Log::Info(
        LogSkyCarrierTrack, "Sky carrier demo {Track}: {Seconds} s, {Channels} channels, {Source}",
        NameOf(kind_), playable.FrameCount() / rocks::math::Max(playable.SampleRate(), 1u),
        playable.ChannelCount(), playable.stream ? "streamed while it plays" : "held in memory");
}

void SkyCarrierTrack::OnTick(const rocks::TickContext&) noexcept {
    if (!sound_.IsValid()) {
        return;
    }

    const double tour = SkyCarrierTourSecondsIn(GetWorld(), tour_);
    const bool music = kind_ == SkyCarrierTrackKind::Music;
    const bool isGlide = kind_ == SkyCarrierTrackKind::Glide;
    // 투어의 시작을 기다리는 동안에는 곡도 기다린다.
    bool held = false;
    (void)GetWorld().With<SkyCarrierTourCamera>(
        tour_, [&held](SkyCarrierTourCamera& camera) noexcept { held = camera.IsHeld(); });
    // 활공 동안 갑판의 시각이 멈추므로 무전도 멈췄다가 이어진다. 배경음악은 잦아든 뒤에 멈추고,
    // 활공 곡은 활공이 아니면 멈춘다.
    const double glide = GlideSecondsAt(tour);
    const bool paused = isGlide ? glide < 0.0 : music ? glide >= MusicFadeSeconds : glide >= 0.0;
    if (held || paused || (!music && tour < 0.0)) {
        Stop();
        seconds_ = paused ? -1.0 : tour;
        return;
    }

    const double seconds = tour < 0.0 ? tour
                           : isGlide  ? glide
                           : music    ? SkyCarrierMusicSecondsAt(tour)
                                      : SkyCarrierDeckLapSecondsAt(tour);
    // 새 바퀴나 활공·터널 장면이거나 투어를 방금 켰으면 곡을 투어 시각에 다시 맞춘다.
    const bool jumped = seconds >= 0.0 && seconds < seconds_ - JumpBack;
    const bool entered = seconds >= 0.0 && seconds_ < 0.0;
    const bool started = playback_.IsValid();
    const auto* audio = GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>();
    const bool ended = started && audio->Status(playback_) == rocks::PlaybackStatus::Finished;
    if (!started || jumped || entered || (!ended && Drifted(seconds))) {
        Play(rocks::math::Max(seconds, 0.0), VolumeAt(tour));
    } else if (ended && seconds < 0.0) {
        Play(0.0, VolumeAt(tour));
    }

    UpdateVolume(tour);
    seconds_ = seconds;
}

float SkyCarrierTrack::VolumeAt(double seconds) const noexcept {
    if (kind_ == SkyCarrierTrackKind::Radio) {
        return SkyCarrierRadioVolume;
    }

    const double glide = GlideSecondsAt(seconds);
    if (kind_ == SkyCarrierTrackKind::Glide) {
        return static_cast<float>(GlideVolume * Smooth(glide / GlideRiseSeconds) *
                                  Smooth((SkyCarrierGlideSeconds - glide) / GlideFadeSeconds));
    }

    if (glide >= 0.0) {
        return static_cast<float>(MusicVolume * (1.0 - Smooth(glide / MusicFadeSeconds)));
    }

    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    const bool racing = seconds >= 0.0 && SkyCarrierTourSortieAt(seconds, leg, legSeconds) &&
                        leg == SkyCarrierSortieLeg::Course;
    const double since = racing ? SkyCarrierSinceRing(legSeconds) : -1.0;
    const double held =
        since < 0.0 ? 0.0 : RingDuck * rocks::platform::PlatformMath::Exp(-since / RingDuckDecay);
    return static_cast<float>(MusicVolume * (1.0 - held) *
                              (1.0 - MusicRadioDuck * SkyCarrierRadioTalkAt(seconds)));
}

void SkyCarrierTrack::UpdateVolume(double seconds) noexcept {
    const float volume = VolumeAt(seconds);
    if (!playback_.IsValid() || rocks::math::Abs(volume - volume_) < VolumeTolerance) {
        return;
    }

    volume_ = volume;
    // 곡이 끝난 뒤에는 실패할 수 있고, 그때는 줄일 것도 없다.
    (void)GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>()->SetParameter(
        playback_, rocks::PlaybackParameter::Volume, volume);
}

void SkyCarrierTrack::OnDestroy(rocks::EndPlayReason) noexcept {
    Stop();
}

double SkyCarrierTrack::PlayedSeconds() noexcept {
    auto* engine = rocks::GetEngineSubsystem<rocks::AudioEngineSubsystem>(GetWorld());
    rocks::audio::AudioOutputDevice* device = engine != nullptr ? engine->Device() : nullptr;
    if (device == nullptr) {
        return 0.0;
    }

    const rocks::audio::AudioMixer& mixer = device->Mixer();
    return static_cast<double>(mixer.CompletedMixFrame()) / mixer.Config().sampleRate;
}

bool SkyCarrierTrack::Drifted(double seconds) noexcept {
    const double played = PlayedSeconds() - playedAt_;
    return seconds >= 0.0 && played > RealignInterval &&
           rocks::math::Abs(playedFrom_ + played - seconds) > DriftLimit;
}

void SkyCarrierTrack::Play(double seconds, float volume) noexcept {
    Stop();
    auto* engine = rocks::GetEngineSubsystem<rocks::AudioEngineSubsystem>(GetWorld());
    const rocks::AudioChunkCacheStats chunks = engine->ChunkCacheStats();
    readsBefore_ = chunks.reads;
    failuresBefore_ = chunks.readFailures;
    starvedBefore_ = StarvedFrames(*engine);

    const rocks::SoundPlayable& playable = *sound_.Get();
    const double rate = playable.SampleRate();
    rocks::PlayOptions options;
    options.volume = volume;
    // voice가 모자라도 곡과 무전은 밀려나지 않는다.
    options.alwaysPlay = true;
    options.fadeInFrames = static_cast<rocks::uint32>(FadeInSeconds * rate);
    // 투어를 중간부터 시작했으면 곡도 그 자리에서 시작한다. 곡보다 뒤면 마지막 frame이다.
    options.startFrame = static_cast<rocks::uint32>(
        rocks::math::Min(seconds * rate, static_cast<double>(playable.FrameCount() - 1)));
    auto played =
        GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>()->Play2D(sound_, rocks::Move(options));
    if (!played) {
        Fail("play", played.Error());
        return;
    }

    playback_ = played.Value();
    playedFrom_ = seconds;
    playedAt_ = PlayedSeconds();
    volume_ = volume;
}

void SkyCarrierTrack::Stop() noexcept {
    auto* audio = GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>();
    auto* engine = rocks::GetEngineSubsystem<rocks::AudioEngineSubsystem>(GetWorld());
    if (!playback_.IsValid() || audio == nullptr || engine == nullptr) {
        return;
    }

    (void)audio->Stop(playback_);
    playback_ = {};
    const rocks::AudioChunkCacheStats chunks = engine->ChunkCacheStats();
    rocks::Log::Info(LogSkyCarrierTrack,
                     "Sky carrier demo {Track} stream: {Reads} chunk reads, {Failed} failed, "
                     "{Starved} frames starved, {Kilobytes} KB cached",
                     NameOf(kind_), chunks.reads - readsBefore_,
                     chunks.readFailures - failuresBefore_, StarvedFrames(*engine) - starvedBefore_,
                     chunks.usedBytes / 1024);
}

void SkyCarrierTrack::Fail(const char* action, rocks::ErrorCode error) noexcept {
    rocks::Log::Error(LogSkyCarrierTrack,
                      "The sky carrier demo could not {Action} its {Track} ({Error})", action,
                      NameOf(kind_), rocks::ErrorCodeName(error));
    sound_ = {};
}

} // namespace sandbox
