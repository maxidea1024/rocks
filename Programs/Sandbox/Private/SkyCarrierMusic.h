#pragma once

#include <AudioAssets/SoundSourceRef.h>
#include <EngineAudio/AudioPlayback.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

class AudioEngineSubsystem;

} // namespace rocks

namespace sandbox {

// 공중 항모 데모의 배경음악이다(Docs/Design/SkyCarrierDemo.ko.md "배경음악"). 긴 곡(SoundClip)을
// 통째로 올리지 않고 재생하면서 파일에서 조금씩 읽는다: 엔진 스트리밍 재생의 실사용 예이기도 하다.
// 곡이 끝날 때마다 읽은 청크 수와 제때 오지 않아 무음이 된 frame 수를 로그로 남긴다.
//
// 투어 중에는 곡의 위치를 투어 시각에 맞춘다(SkyCarrierMusicSecondsAt): 바퀴가 돌거나 터널 장면에
// 들어가면 그 자리부터 다시 틀고, 화면이 밀려 박자가 어긋나도 다시 맞춘다. 투어가 아니면 끝난 뒤
// 다시 튼다. 오디오 장치나 곡이 없으면 아무것도 하지 않는다. 실패는 Error 로그를 한 번 남긴다.
//
// 스레드: World의 게임 스레드 전용이다.
class SkyCarrierMusic final : public rocks::Actor {
    ROCKS_NATIVE_TYPE(SkyCarrierMusic, rocks::Actor, 0x7a35c1e80f6d4b92ull, 0x9d24be07f3185ac6ull)

public:
    explicit SkyCarrierMusic(rocks::Allocator& allocator) noexcept;

    // tour는 SkyCarrierTourCamera, clip은 SoundClip 에셋이다. FinishSpawning 전에 부른다.
    void Setup(rocks::ObjectHandle tour, rocks::AssetId clip) noexcept {
        tour_ = tour;
        clip_ = clip;
    }

    void OnStart() noexcept override;
    void OnTick(const rocks::TickContext& context) noexcept override;
    void OnDestroy(rocks::EndPlayReason reason) noexcept override;

private:
    // 투어 시각(초)이다. 투어 중이 아니면 음수다.
    double TourSeconds() noexcept;
    // 투어 시각과 곡이 어긋났는가다. 곡은 실제 시간으로, 투어는 프레임 시간으로 흐른다.
    bool Drifted(double seconds) const noexcept;
    void Play(double seconds) noexcept;
    // 링을 뚫는 순간 곡을 줄였다가 되돌린다.
    void Duck(double seconds) noexcept;
    // 재생을 멈추고 스트리밍 계수를 로그로 남긴다.
    void Stop() noexcept;
    void Fail(const char* action, rocks::ErrorCode error) noexcept;

    rocks::Allocator& allocator_;
    rocks::ObjectHandle tour_;
    rocks::AssetId clip_;
    rocks::SoundSourceRef sound_;
    rocks::PlaybackHandle playback_;
    // 지난 tick의 곡의 위치다. 투어 중이 아니었으면 음수다.
    double seconds_ = -1.0;
    // 재생을 시작한 곡의 위치(초)와 그때의 실제 시각(ns)이다.
    double playedFrom_ = 0.0;
    rocks::uint64 playedAt_ = 0;
    // 마지막으로 보낸 음량이다.
    float volume_ = 0.0f;
    // 재생을 시작할 때의 계수다.
    rocks::uint64 readsBefore_ = 0;
    rocks::uint64 failuresBefore_ = 0;
    rocks::uint64 starvedBefore_ = 0;
};

} // namespace sandbox
