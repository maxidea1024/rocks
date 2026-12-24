#include "SkyCarrierMusic.h"

#include "SkyCarrierCourse.h"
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
#include <Platform/Clock.h>
#include <Platform/PlatformMath.h>
#include <World/World.h>

namespace sandbox {

namespace {

inline constexpr rocks::LogCategory LogSkyCarrierMusic{"Sandbox.SkyCarrierMusic"};

// 동기 로드 위치 이름이다(AssetManager::LoadBlocking site).
constexpr const char MusicLoadSite[] = "Sky carrier music";
// 기관 소리와 종소리가 묻히지 않는 음량이다.
constexpr float MusicVolume = 0.5f;
// 링을 뚫는 순간 줄이는 몫과 되돌아오는 빠르기(초)다. 굉음이 앞으로 나오되 곡의 박자는 끊기지
// 않는다.
constexpr double RingDuck = 0.28;
constexpr double RingDuckDecay = 0.18;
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

} // namespace

SkyCarrierMusic::SkyCarrierMusic(rocks::Allocator& allocator) noexcept
    : Actor(allocator), allocator_(allocator) {
    PrimaryTick().tick = true;
    PrimaryTick().phase = rocks::TickPhase::PreRender;
}

void SkyCarrierMusic::OnStart() noexcept {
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
    auto lease = assets->Manager().LoadBlocking(request, MusicLoadSite);
    if (!lease) {
        Fail("load its music", lease.Error());
        return;
    }

    auto sound = engine->MakeLoadedPlayable(assets->Manager(), lease.Value(), allocator_);
    if (!sound) {
        Fail("prepare its music", sound.Error());
        return;
    }

    sound_ = rocks::Move(sound.Value());
    const rocks::SoundPlayable& playable = *sound_.Get();
    rocks::Log::Info(
        LogSkyCarrierMusic, "Sky carrier demo music: {Seconds} s, {Channels} channels, {Source}",
        playable.FrameCount() / rocks::math::Max(playable.SampleRate(), 1u),
        playable.ChannelCount(), playable.stream ? "streamed while it plays" : "held in memory");
}

void SkyCarrierMusic::OnTick(const rocks::TickContext&) noexcept {
    if (!sound_.IsValid()) {
        return;
    }

    const double tour = TourSeconds();
    const double seconds = tour < 0.0 ? tour : SkyCarrierMusicSecondsAt(tour);
    // 새 바퀴나 터널 장면이거나 투어를 방금 켰으면 곡을 투어 시각에 다시 맞춘다.
    const bool jumped = seconds >= 0.0 && seconds < seconds_ - JumpBack;
    const bool entered = seconds >= 0.0 && seconds_ < 0.0;
    const bool started = playback_.IsValid();
    const auto* audio = GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>();
    const bool ended = started && audio->Status(playback_) == rocks::PlaybackStatus::Finished;
    if (!started || jumped || entered || (!ended && Drifted(seconds))) {
        Play(rocks::math::Max(seconds, 0.0));
    } else if (ended && seconds < 0.0) {
        Play(0.0);
    }

    Duck(tour);
    seconds_ = seconds;
}

void SkyCarrierMusic::Duck(double seconds) noexcept {
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    const bool racing = seconds >= 0.0 && SkyCarrierTourSortieAt(seconds, leg, legSeconds) &&
                        leg == SkyCarrierSortieLeg::Course;
    const double since = racing ? SkyCarrierSinceRing(legSeconds) : -1.0;
    const double held =
        since < 0.0 ? 0.0 : RingDuck * rocks::platform::PlatformMath::Exp(-since / RingDuckDecay);
    const auto volume = static_cast<float>(MusicVolume * (1.0 - held));
    if (!playback_.IsValid() || rocks::math::Abs(volume - volume_) < VolumeTolerance) {
        return;
    }

    volume_ = volume;
    // 곡이 끝난 뒤에는 실패할 수 있고, 그때는 줄일 것도 없다.
    (void)GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>()->SetParameter(
        playback_, rocks::PlaybackParameter::Volume, volume);
}

void SkyCarrierMusic::OnDestroy(rocks::EndPlayReason) noexcept {
    Stop();
}

double SkyCarrierMusic::TourSeconds() noexcept {
    double seconds = -1.0;
    (void)GetWorld().With<SkyCarrierTourCamera>(
        tour_, [&seconds](SkyCarrierTourCamera& tour) noexcept {
            seconds = tour.IsActive() ? tour.TourSeconds() : -1.0;
        });
    return seconds;
}

bool SkyCarrierMusic::Drifted(double seconds) const noexcept {
    const double played =
        static_cast<double>(rocks::platform::MonotonicNanoseconds() - playedAt_) * 1.0e-9;
    return seconds >= 0.0 && played > RealignInterval &&
           rocks::math::Abs(playedFrom_ + played - seconds) > DriftLimit;
}

void SkyCarrierMusic::Play(double seconds) noexcept {
    Stop();
    auto* engine = rocks::GetEngineSubsystem<rocks::AudioEngineSubsystem>(GetWorld());
    const rocks::AudioChunkCacheStats chunks = engine->ChunkCacheStats();
    readsBefore_ = chunks.reads;
    failuresBefore_ = chunks.readFailures;
    starvedBefore_ = StarvedFrames(*engine);

    const rocks::SoundPlayable& playable = *sound_.Get();
    const double rate = playable.SampleRate();
    rocks::PlayOptions options;
    options.volume = MusicVolume;
    options.fadeInFrames = static_cast<rocks::uint32>(FadeInSeconds * rate);
    // 투어를 중간부터 시작했으면 곡도 그 자리에서 시작한다. 곡보다 뒤면 마지막 frame이다.
    options.startFrame = static_cast<rocks::uint32>(
        rocks::math::Min(seconds * rate, static_cast<double>(playable.FrameCount() - 1)));
    auto played =
        GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>()->Play2D(sound_, rocks::Move(options));
    if (!played) {
        Fail("play its music", played.Error());
        return;
    }

    playback_ = played.Value();
    playedFrom_ = seconds;
    playedAt_ = rocks::platform::MonotonicNanoseconds();
    volume_ = MusicVolume;
}

void SkyCarrierMusic::Stop() noexcept {
    auto* audio = GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>();
    auto* engine = rocks::GetEngineSubsystem<rocks::AudioEngineSubsystem>(GetWorld());
    if (!playback_.IsValid() || audio == nullptr || engine == nullptr) {
        return;
    }

    (void)audio->Stop(playback_);
    playback_ = {};
    const rocks::AudioChunkCacheStats chunks = engine->ChunkCacheStats();
    rocks::Log::Info(LogSkyCarrierMusic,
                     "Sky carrier demo music stream: {Reads} chunk reads, {Failed} failed, "
                     "{Starved} frames starved, {Kilobytes} KB cached",
                     chunks.reads - readsBefore_, chunks.readFailures - failuresBefore_,
                     StarvedFrames(*engine) - starvedBefore_, chunks.usedBytes / 1024);
}

void SkyCarrierMusic::Fail(const char* action, rocks::ErrorCode error) noexcept {
    rocks::Log::Error(LogSkyCarrierMusic, "The sky carrier demo could not {Action} ({Error})",
                      action, rocks::ErrorCodeName(error));
    sound_ = {};
}

} // namespace sandbox
