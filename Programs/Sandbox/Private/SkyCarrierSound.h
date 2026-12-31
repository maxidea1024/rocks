#pragma once

#include "SandboxView.h"
#include "SkyCarrierSoundGraphs.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <World/Actor.h>

namespace sandbox {

// 음원의 종류다.
enum class SkyCarrierSoundKind : rocks::uint8 {
    Fan,
    Rotor,
    Jet
};

// 음원 하나다: root에 붙어 다니고 offset(root 기준 cm)에서 난다.
struct SkyCarrierSoundSource {
    SkyCarrierSoundKind kind = SkyCarrierSoundKind::Fan;
    rocks::ObjectHandle root;
    rocks::Vec3d offset;
    float volume = 1.0f;
    // 크기에 따른 음높이다([0.4, 2]). 큰 기관일수록 낮다.
    float pitch = 1.0f;
    // 투어의 출격 장면에서 조종석이 실린 기체(강습기)인가다: 이함 때 추력이 서서히 오르고, 조종사
    // 시점에서는 기체를 타고 들린다.
    bool ownAircraft = false;
    // 링 코스의 끝에서 도약하는 기체(0번)인가다: 점화에 맞춰 추력이 잦아들었다 솟는다.
    bool leaps = false;
};

// 공중 항모 데모의 소리를 내는 Actor다(Docs/Design/SkyCarrierDemo.ko.md "소리"). 프레임마다 음원을
// 기체에 맞춰 옮기고 도플러·구름·조종석에 따라 음높이와 음색을 정한다. 카메라가 정해진 뒤(PreRender
// 단계)에 돌아, 엔진이 넣는 듣는 점(PlayerListenerSubsystem)과 같은 프레임의 화면으로 계산한다.
//
// 사용 예(맵 채우기 — FinishSpawning 전에 음원과 투어를 넣는다):
//   world.With<SkyCarrierSound>(sound, [&](SkyCarrierSound& value) noexcept {
//       return value.AddSource({SkyCarrierSoundKind::Jet, fighter, nozzle, 1.0f, 1.0f}); });
//
// 오디오 장치가 없으면 아무것도 하지 않는다. 재생 실패는 Error 로그를 한 번 남기고 그 음원을 뺀다.
// 스레드: World의 게임 스레드 전용이다.
class SkyCarrierSound final : public rocks::Actor {
    ROCKS_NATIVE_TYPE(SkyCarrierSound, rocks::Actor, 0x5e0b7c42f1a93d86ull, 0xc83d1f6e90b2574aull)

public:
    explicit SkyCarrierSound(rocks::Allocator& allocator) noexcept;

    // origin은 항모의 제자리(월드 cm — 구름 높이의 기준), tour는 SkyCarrierTourCamera다.
    void SetTour(const rocks::Vec3d& origin, rocks::ObjectHandle tour) noexcept {
        origin_ = origin;
        tour_ = tour;
    }

    // 오류: 목록 할당 실패 OutOfMemory.
    rocks::Result<void> AddSource(const SkyCarrierSoundSource& source) noexcept;

    void OnStart() noexcept override;
    void OnTick(const rocks::TickContext& context) noexcept override;
    void OnDestroy(rocks::EndPlayReason reason) noexcept override;

private:
    // 아직 보내지 않은 값이다. 어떤 파라미터도 이만큼 작지 않다.
    static constexpr float Unsent = -1.0e6f;

    // 재생 하나와 마지막에 보낸 값이다(같은 값은 다시 보내지 않는다).
    struct Voice {
        rocks::PlaybackHandle playback;
        float volume = Unsent;
        float pitch = Unsent;
        float cutoff = Unsent;
        // 그래프 파라미터 둘이다(Power·Behind 또는 Strength·Cloud).
        float first = Unsent;
        float second = Unsent;
    };

    struct Emitter {
        SkyCarrierSoundSource source;
        rocks::AudioEmitterId emitter;
        Voice voice;
        double distance = -1.0;
    };

    // 이번 프레임의 듣는 상태다.
    struct Hearing {
        LocalView view;
        double cloud = 0.0;
        // 무전의 말소리가 들리는 정도(0–1)다.
        double radio = 0.0;
        bool cockpit = false;
        // 골짜기를 활공하는 장면이다.
        bool gliding = false;
        // 구름 높이에 있지만 구름 사이의 맑은 곳이다.
        bool clearAir = false;
        // 이함 장면이면 그 구간의 시각(초), 아니면 음수다.
        double launchSeconds = -1.0;
        // 링 코스면 그 구간의 시각(초), 아니면 음수다.
        double courseSeconds = -1.0;
        // 터널 장면이면 그 구간의 시각(초), 아니면 음수다.
        double tunnelSeconds = -1.0;
    };

    void Start(const SkyCarrierSounds& sounds) noexcept;
    Hearing Listen() noexcept;
    void UpdateEmitter(const Hearing& hearing, double deltaSeconds, Emitter& emitter) noexcept;
    void UpdateAmbience(const Hearing& hearing) noexcept;
    double CloudAt(double worldZ) const noexcept;
    void Send(rocks::PlaybackHandle playback, rocks::PlaybackParameter parameter, float& sent,
              float value) noexcept;
    void SendGraph(rocks::PlaybackHandle playback, rocks::StringView name, float& sent,
                   float value) noexcept;
    // 실패는 한 번만 Error 로그로 남긴다.
    void Report(const char* action, rocks::ErrorCode error) noexcept;

    rocks::Allocator& allocator_;
    rocks::Array<Emitter> emitters_;
    Voice wind_;
    Voice cockpit_;
    Voice blast_;
    // 링 굉음의 화음과 가락으로 마지막에 보낸 음이다.
    float blastChord_ = Unsent;
    float blastNote_ = Unsent;
    // 소리를 틀기 시작했다. 오디오 장치가 없으면 거짓으로 남는다.
    bool started_ = false;
    rocks::Vec3d origin_;
    rocks::ObjectHandle tour_;
    bool failed_ = false;
};

} // namespace sandbox
