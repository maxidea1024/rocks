#include "SkyCarrierSound.h"

#include "SkyCarrierCourse.h"
#include "SkyCarrierGlide.h"
#include "SkyCarrierRadio.h"
#include "SkyCarrierRig.h"
#include "SkyCarrierSortie.h"
#include "SkyCarrierTour.h"
#include "SkyCarrierTunnel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Engine/Engine.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <Platform/PlatformMath.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace sandbox {

namespace {

inline constexpr rocks::LogCategory LogSkyCarrierSound{"Sandbox.SkyCarrierSound"};

// 음속(cm/s)과 도플러가 바꾸는 음높이의 한계다. 음원보다 화면이 빠르게 튀면(장면 전환) 무시한다.
constexpr double SoundSpeed = 34000.0;
constexpr double MinDoppler = 0.6;
constexpr double MaxDoppler = 1.7;
// 엔진이 받는 음높이 범위다(EngineAudio MinPitch·MaxPitch).
constexpr double MinSentPitch = 0.4;
constexpr double MaxSentPitch = 2.0;
// 구름 윗면이다(항모 제자리 기준 cm — M_CarrierClouds DeckAtShip). 이 사이에서 먹먹해진다.
constexpr double CloudFull = -89000.0;
constexpr double CloudGone = -81000.0;
// 구름 아랫면이다(월드 cm — SkyCarrierSky.cpp Looks). 이보다 낮으면 다시 맑다.
constexpr double CloudBaseClear = 112000.0;
constexpr double CloudBaseFull = 126000.0;
// 맑은 하늘과 구름 속, 조종석 유리 안의 차단 주파수(Hz)다.
constexpr double OpenCutoff = 20000.0;
constexpr double CloudCutoff = 700.0;
constexpr double CockpitCutoff = 1100.0;
constexpr double HullCutoff = 450.0;
// 조종석 안에서 들리는 바깥 소리와 자기 기관의 비율이다.
constexpr double CockpitOutside = 0.45;
constexpr double CockpitEngine = 0.55;
// 음원이 구름 속이면 소리도 줄어든다.
constexpr double CloudLoss = 0.45;
// 이함하는 기체의 기관이 갑판에서 도는 세기다. 여기서 추력(SkyCarrierLaunchControls)을 따라 오른다.
constexpr double IdlePower = 0.2;
constexpr double CruisePower = 0.85;
// 바람과 조종석의 음량이다.
constexpr double WindVolume = 1.9;
constexpr double WindInCockpit = 0.15;
// 터널에서 고리를 지나는 순간 바람이 커지는 몫이다.
constexpr double LampGust = 0.9;
constexpr double CockpitVolume = 0.9;
// 링 코스와 터널에서 카메라가 바짝 쫓는 기체는 이만큼 줄여 종소리와 바람을 남긴다(거리는 cm).
constexpr double ChaseLevel = 0.42;
constexpr double ChaseDistance = 6000.0;
// 활공에서는 기관을 줄이고 바람을 키운다.
constexpr double GlideEngine = 0.5;
constexpr double GlideWind = 1.35;
// 링을 뚫는 굉음이다: 음량, 충격과 여운이 사라지는 빠르기(초), 마지막 링의 긴 여운이다.
constexpr double BlastVolume = 1.0;
constexpr double BlastHitDecay = 0.09;
constexpr double BlastTailDecay = 0.45;
constexpr double FinaleTailDecay = 1.6;
// 무전이 들리는 동안 기관 소리를 줄이는 몫이다.
constexpr double EngineRadioDuck = 0.55;
// 이보다 작은 변화는 보내지 않는다.
constexpr float SendTolerance = 0.002f;

const rocks::SoundSourceRef& SoundOf(const SkyCarrierSounds& sounds,
                                     SkyCarrierSoundKind kind) noexcept {
    return kind == SkyCarrierSoundKind::Fan     ? sounds.fan
           : kind == SkyCarrierSoundKind::Rotor ? sounds.rotor
                                                : sounds.jet;
}

// low와 high 사이를 로그 눈금으로 섞는다(주파수).
double MixFrequency(double low, double high, double alpha) noexcept {
    return low * rocks::platform::PlatformMath::Pow(high / low, alpha);
}

} // namespace

SkyCarrierSound::SkyCarrierSound(rocks::Allocator& allocator) noexcept
    : Actor(allocator), allocator_(allocator), emitters_(allocator) {
    PrimaryTick().tick = true;
    PrimaryTick().phase = rocks::TickPhase::PreRender;
}

rocks::Result<void> SkyCarrierSound::AddSource(const SkyCarrierSoundSource& source) noexcept {
    Emitter emitter;
    emitter.source = source;
    return emitters_.TryEmplaceBack(emitter)
               ? rocks::Result<void>::Success()
               : rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
}

void SkyCarrierSound::OnStart() noexcept {
    const auto* audio = GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>();
    if (audio == nullptr || !audio->Scene().IsValid()) {
        rocks::Log::Info(LogSkyCarrierSound, "No audio device: the sky carrier demo is silent");
        return;
    }

    auto sounds = MakeSkyCarrierSounds(allocator_);
    if (!sounds) {
        Report("make its sounds", sounds.Error());
        return;
    }

    Start(sounds.Value());
}

void SkyCarrierSound::Start(const SkyCarrierSounds& sounds) noexcept {
    auto& audio = *GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>();
    for (Emitter& emitter : emitters_) {
        auto registered = audio.RegisterEmitter(origin_);
        if (!registered) {
            Report("register an emitter", registered.Error());
            continue;
        }

        emitter.emitter = registered.Value();
        rocks::PlayOptions options;
        // 첫 OnTick이 음량을 정할 때까지 조용하다.
        options.volume = 0.0f;
        auto played = audio.PlayAttached(emitter.emitter, SoundOf(sounds, emitter.source.kind),
                                         rocks::Move(options));
        if (!played) {
            Report("play an aircraft sound", played.Error());
            continue;
        }

        emitter.voice.playback = played.Value();
    }

    // 하나가 시작하지 못해도 나머지는 울린다.
    const auto startBed = [this, &audio](const auto& sound, Voice& voice,
                                         const char* action) noexcept {
        rocks::PlayOptions options;
        options.volume = 0.0f;
        auto played = audio.Play2D(sound, rocks::Move(options));
        if (!played) {
            Report(action, played.Error());
            return;
        }

        voice.playback = played.Value();
    };
    startBed(sounds.wind, wind_, "play the wind");
    startBed(sounds.cockpit, cockpit_, "play the cockpit");
    startBed(sounds.blast, blast_, "play the ring blast");
    started_ = true;
    rocks::Log::Info(LogSkyCarrierSound,
                     "Sky carrier demo sound: {Count} sources, two beds and a ring blast",
                     emitters_.Size());
}

void SkyCarrierSound::OnDestroy(rocks::EndPlayReason) noexcept {
    if (auto* audio = GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>(); audio != nullptr) {
        for (const Emitter& emitter : emitters_) {
            if (emitter.voice.playback.IsValid()) {
                (void)audio->Stop(emitter.voice.playback);
            }

            if (emitter.emitter.IsValid()) {
                audio->UnregisterEmitter(emitter.emitter);
            }
        }

        const Voice* const beds[] = {&wind_, &cockpit_, &blast_};
        for (const Voice* bed : beds) {
            if (bed->playback.IsValid()) {
                (void)audio->Stop(bed->playback);
            }
        }
    }
}

void SkyCarrierSound::OnTick(const rocks::TickContext& context) noexcept {
    if (!started_) {
        return;
    }

    const Hearing hearing = Listen();
    for (Emitter& emitter : emitters_) {
        if (emitter.voice.playback.IsValid()) {
            UpdateEmitter(hearing, context.deltaSeconds, emitter);
        }
    }

    UpdateAmbience(hearing);
}

SkyCarrierSound::Hearing SkyCarrierSound::Listen() noexcept {
    Hearing hearing;
    // 듣는 자리는 엔진이 같은 시점으로 넣는다(PlayerListenerSubsystem).
    (void)FindLocalView(GetWorld(), hearing.view);
    const double seconds = SkyCarrierTourSecondsIn(GetWorld(), tour_);
    hearing.radio = SkyCarrierRadioTalkAt(seconds);
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    if (seconds >= 0.0 && SkyCarrierTourSortieAt(seconds, leg, legSeconds)) {
        hearing.cockpit = leg == SkyCarrierSortieLeg::Return;
        hearing.gliding = leg == SkyCarrierSortieLeg::Glide;
        hearing.launchSeconds = leg == SkyCarrierSortieLeg::Launch ? legSeconds : -1.0;
        hearing.courseSeconds = leg == SkyCarrierSortieLeg::Course ? legSeconds : -1.0;
        hearing.tunnelSeconds = leg == SkyCarrierSortieLeg::Tunnel ? legSeconds : -1.0;
    }

    // 활공의 마지막 컷은 뭉게구름 사이의 맑은 곳을 난다. 높이로만 보면 구름 속이다.
    hearing.clearAir =
        hearing.gliding && SkyCarrierGlideCutAt(legSeconds) + 1 == SkyCarrierGlideCutCount;
    hearing.cloud = hearing.clearAir ? 0.0 : CloudAt(hearing.view.camera.location.z);
    return hearing;
}

void SkyCarrierSound::UpdateEmitter(const Hearing& hearing, double deltaSeconds,
                                    Emitter& emitter) noexcept {
    const SkyCarrierSoundSource& source = emitter.source;
    rocks::Vec3d location;
    rocks::Vec3d forward;
    rocks::Quatd rotation;
    bool visible = false;
    auto read = GetWorld().With<rocks::SceneComponent>(
        source.root, [&](rocks::SceneComponent& root) noexcept {
            rotation = root.WorldQuaternion();
            forward = rotation.RotateVector(rocks::Vec3d(1.0, 0.0, 0.0));
            location = root.WorldLocation() + rotation.RotateVector(source.offset);
            visible = root.IsVisible();
        });
    if (!read || !visible) {
        // 다시 나타날 때 지난 거리로 도플러를 계산하지 않는다.
        emitter.distance = -1.0;
        Send(emitter.voice.playback, rocks::PlaybackParameter::Volume, emitter.voice.volume, 0.0f);
        return;
    }

    GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>()->UpdateEmitter(emitter.emitter, location,
                                                                         rotation);
    const rocks::Vec3d toListener = hearing.view.camera.location - location;
    const double distance = toListener.Length();
    double doppler = 1.0;
    if (emitter.distance >= 0.0 && deltaSeconds > 0.0 && !hearing.view.camera.cameraCut &&
        !hearing.view.blending) {
        const double approach = (emitter.distance - distance) / deltaSeconds;
        // 소리보다 빨리 다가오는 것은 순간이동이다. 빨리 멀어지는 것(도약)은 가장 낮은 음에 머문다.
        if (approach < SoundSpeed) {
            doppler = rocks::math::Clamp(
                SoundSpeed / rocks::math::Max(SoundSpeed - approach, SoundSpeed / MaxDoppler),
                MinDoppler, MaxDoppler);
        }
    }

    emitter.distance = distance;
    const double cloud =
        hearing.clearAir ? 0.0 : rocks::math::Max(hearing.cloud, CloudAt(location.z));
    double volume =
        source.volume * (1.0 - CloudLoss * cloud) * (1.0 - EngineRadioDuck * hearing.radio);
    double cutoff = MixFrequency(OpenCutoff, CloudCutoff, cloud);
    if (hearing.cockpit) {
        volume *= source.ownAircraft ? CockpitEngine : CockpitOutside;
        cutoff = rocks::math::Min(cutoff, source.ownAircraft ? HullCutoff : CockpitCutoff);
    }

    if (hearing.courseSeconds >= 0.0 || hearing.tunnelSeconds >= 0.0) {
        volume *= rocks::math::Lerp(
            ChaseLevel, 1.0, rocks::math::SmoothStep(ChaseDistance, 3.0 * ChaseDistance, distance));
    }

    if (hearing.gliding) {
        volume *= GlideEngine;
    }

    Voice& voice = emitter.voice;
    Send(voice.playback, rocks::PlaybackParameter::Volume, voice.volume,
         static_cast<float>(volume));
    Send(
        voice.playback, rocks::PlaybackParameter::Pitch, voice.pitch,
        static_cast<float>(rocks::math::Clamp(source.pitch * doppler, MinSentPitch, MaxSentPitch)));
    Send(voice.playback, rocks::PlaybackParameter::LowPassFrequency, voice.cutoff,
         static_cast<float>(cutoff));
    if (source.kind != SkyCarrierSoundKind::Jet) {
        return;
    }

    double power = CruisePower;
    if (source.ownAircraft && hearing.launchSeconds >= 0.0) {
        SkyCarrierControls controls;
        SkyCarrierLaunchControls(hearing.launchSeconds, 0.0, controls);
        power = rocks::math::Lerp(IdlePower, 1.0, static_cast<double>(controls.throttle));
    }

    if (source.leaps && hearing.courseSeconds >= 0.0) {
        // 도약: 힘을 모으는 동안 소리가 잦아들었다가 끝까지 솟는다.
        power = rocks::math::Lerp(power, IdlePower, SkyCarrierGatherAt(hearing.courseSeconds));
        power = rocks::math::Lerp(power, 1.0,
                                  rocks::math::Min(SkyCarrierBurnerAt(hearing.courseSeconds), 1.0));
    }

    const double facing =
        distance > 1.0
            ? (toListener.x * forward.x + toListener.y * forward.y + toListener.z * forward.z) /
                  distance
            : 0.0;
    SendGraph(voice.playback, SkyCarrierJetPower, voice.first, static_cast<float>(power));
    SendGraph(voice.playback, SkyCarrierJetBehind, voice.second,
              static_cast<float>(0.5 - 0.5 * facing));
}

void SkyCarrierSound::UpdateAmbience(const Hearing& hearing) noexcept {
    // 터널의 고리가 곁을 지날 때마다 바람이 부딪친다.
    const double gust =
        hearing.tunnelSeconds >= 0.0 ? LampGust * SkyCarrierLampPulse(hearing.tunnelSeconds) : 0.0;
    Send(wind_.playback, rocks::PlaybackParameter::Volume, wind_.volume,
         static_cast<float>(WindVolume * (hearing.gliding ? GlideWind : 1.0) * (1.0 + gust)));
    SendGraph(wind_.playback, SkyCarrierWindStrength, wind_.first,
              static_cast<float>(hearing.cockpit ? WindInCockpit : 1.0));
    SendGraph(wind_.playback, SkyCarrierWindCloud, wind_.second, static_cast<float>(hearing.cloud));
    Send(cockpit_.playback, rocks::PlaybackParameter::Volume, cockpit_.volume,
         static_cast<float>(hearing.cockpit ? CockpitVolume : 0.0));
    const bool boosted = hearing.courseSeconds >= SkyCarrierBoostSeconds;
    const double since = boosted ? hearing.courseSeconds - SkyCarrierBoostSeconds
                         : hearing.courseSeconds >= 0.0 ? SkyCarrierSinceRing(hearing.courseSeconds)
                                                        : -1.0;
    double hit = 0.0;
    double tail = 0.0;
    if (since >= 0.0) {
        const rocks::uint32 last = SkyCarrierRingsPassed(hearing.courseSeconds) - 1;
        const SkyCarrierRing ring = SkyCarrierRingAt(origin_, last);
        const double decay = last + 1 == SkyCarrierCourseRings ? FinaleTailDecay : BlastTailDecay;
        hit = rocks::platform::PlatformMath::Exp(-since / BlastHitDecay);
        tail = rocks::platform::PlatformMath::Exp(-since / decay);
        // 도약의 굉음은 으뜸음만 울린다.
        SendGraph(blast_.playback, SkyCarrierBlastStep, blastChord_, boosted ? 0.0f : ring.chord);
        SendGraph(blast_.playback, SkyCarrierBlastNote, blastNote_, boosted ? 0.0f : ring.melody);
    }

    Send(blast_.playback, rocks::PlaybackParameter::Volume, blast_.volume,
         static_cast<float>(BlastVolume));
    SendGraph(blast_.playback, SkyCarrierBlastHit, blast_.first, static_cast<float>(hit));
    SendGraph(blast_.playback, SkyCarrierBlastTail, blast_.second, static_cast<float>(tail));
}

double SkyCarrierSound::CloudAt(double worldZ) const noexcept {
    return (1.0 - rocks::math::SmoothStep(CloudFull, CloudGone, worldZ - origin_.z)) *
           rocks::math::SmoothStep(CloudBaseClear, CloudBaseFull, worldZ);
}

void SkyCarrierSound::Send(rocks::PlaybackHandle playback, rocks::PlaybackParameter parameter,
                           float& sent, float value) noexcept {
    if (!playback.IsValid()) {
        return;
    }

    const float change = rocks::math::Abs(value - sent);
    if (sent != Unsent &&
        change <= SendTolerance * rocks::math::Max(rocks::math::Abs(sent), 1.0f)) {
        return;
    }

    auto set = GetWorld().GetSubsystem<rocks::AudioWorldSubsystem>()->SetParameter(
        playback, parameter, value);
    if (!set) {
        Report("change a sound", set.Error());
        return;
    }

    sent = value;
}

void SkyCarrierSound::SendGraph(rocks::PlaybackHandle playback, rocks::StringView name, float& sent,
                                float value) noexcept {
    if (!playback.IsValid() ||
        (sent != Unsent && rocks::math::Abs(value - sent) <= SendTolerance)) {
        return;
    }

    auto* engine = rocks::GetEngineSubsystem<rocks::AudioEngineSubsystem>(GetWorld());
    if (engine == nullptr) {
        return;
    }

    if (auto set = engine->SetFloatParameter(playback, name, value); !set) {
        Report("change a sound graph input", set.Error());
        return;
    }

    sent = value;
}

void SkyCarrierSound::Report(const char* action, rocks::ErrorCode error) noexcept {
    if (!failed_) {
        rocks::Log::Error(LogSkyCarrierSound, "The sky carrier demo could not {Action} ({Error})",
                          action, rocks::ErrorCodeName(error));
        failed_ = true;
    }
}

} // namespace sandbox
