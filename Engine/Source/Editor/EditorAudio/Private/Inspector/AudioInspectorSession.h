#pragma once

#include "AudioInspectorModel.h"
#include "AudioInspectorNames.h"
#include "AudioInspectorOutput.h"

#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class AudioEngineSubsystem;

} // namespace rocks

namespace rocks::editor {

class ShellExtensions;
class SoundPreviewPlayer;
class TryoutAudio;

// 어느 오디오 엔진을 볼지다.
enum class AudioInspectorSource : uint8 {
    // Tryout이 돌면 Tryout, 아니면 미리듣기다.
    Automatic,
    Tryout,
    Preview
};

// 지금 보이는 것이다. 보이지 않는 것은 재지 않는다.
struct AudioInspectorShown {
    bool panel = false;
    bool buses = false;
    bool output = false;
};

// Audio Inspector가 보는 엔진과 그 명령이다(Docs/Design/AudioSystem 3.61.5절). 볼 엔진을 고르고,
// 보이는 동안만 들여다보기, 버스 meter, 출력 듣기를 켜고, 모델을 채운다. Tryout이 끝나면 마지막
// 테이블을 남긴다. UI 스레드 전용이다.
//
// 사용 예(셸 프레임마다):
//   session.Attach({.extensions = extensions, .player = player, .tryout = tryout});
//   if (session.Tick(seconds, panel.Shown())) { panel.Refresh(); }
//   session.Detach();   // player와 tryout을 놓기 전에
class AudioInspectorSession final : private AudioInspectorNames {
public:
    // 재생기와 셸 재료다(Detach까지 산다).
    struct Engines {
        ShellExtensions& extensions;
        SoundPreviewPlayer& player;
        TryoutAudio& tryout;
    };

    // 테이블을 고치는 간격이다. 줄이 움직이는 동안 읽을 수 있어야 한다.
    static constexpr double UpdateSeconds = 0.05;

    explicit AudioInspectorSession(Allocator& allocator) noexcept;
    ~AudioInspectorSession() noexcept;

    AudioInspectorSession(const AudioInspectorSession&) = delete;
    AudioInspectorSession& operator=(const AudioInspectorSession&) = delete;

    void Attach(const Engines& engines) noexcept;
    // 켠 것을 모두 끄고 엔진을 놓는다.
    void Detach() noexcept;

    // 볼 엔진을 맞추고, UpdateSeconds가 지났으면 모델을 고친다. 고쳤거나 보는 엔진이 바뀌었으면
    // 참이다. 출력의 소리는 부를 때마다 넣는다. seconds는 줄어들지 않는 시각이다.
    bool Tick(double seconds, const AudioInspectorShown& shown) noexcept;

    // 참이면 엔진을 놓고 테이블을 비운 뒤, 풀 때까지 다시 보지 않는다. 지어낸 줄로 화면을
    // 확인하는 동안 쓴다.
    void SetPaused(bool paused) noexcept;

    // 끝난 줄을 지우거나 출력의 값이 내려오느라 프레임이 더 필요한지다.
    bool NeedsFrames() const noexcept {
        return (inspecting_ && model_.RowCount() != 0) || output_.NeedsFrames();
    }

    // 보는 엔진이다. 끝났으면 null이다. 다음 Tick까지 유효하다. 재생을 바꾸는 명령은 이 클래스의
    // 것을 쓴다(Tryout은 세션 안에서 불러야 한다).
    AudioEngineSubsystem* Audio() const noexcept;

    // 보는 엔진이 바뀔 때마다 오른다. 앞 엔진의 값을 지울 때를 안다.
    uint64 WatchCount() const noexcept {
        return watchCount_;
    }

    AudioInspectorNames& Names() noexcept {
        return *this;
    }

    AudioInspectorOutput& Output() noexcept {
        return output_;
    }

    void SetSource(AudioInspectorSource source) noexcept {
        source_ = source;
    }

    AudioInspectorSource Source() const noexcept {
        return source_;
    }

    // 지금 테이블의 엔진이다(Tryout이나 Preview). 아직 본 엔진이 없으면 Automatic이다.
    AudioInspectorSource Watched() const noexcept {
        return watched_.source;
    }

    // 테이블의 엔진이 아직 도는지다. 거짓이면 테이블은 마지막 모습이다.
    bool IsLive() const noexcept {
        return Audio() != nullptr;
    }

    AudioInspectorModel& Model() noexcept {
        return model_;
    }

    const AudioInspectorModel& Model() const noexcept {
        return model_;
    }

    // 사운드 에셋을 끄거나 혼자 듣는다. 보는 엔진에만 걸린다. 오류: 도는 엔진이 없음 NotReady,
    // AudioEngineSubsystem::SetSoundMuted의 오류.
    Result<void> SetMuted(AssetId sound, bool muted) noexcept;
    Result<void> SetSolo(AssetId sound, bool solo) noexcept;
    void ClearMutesAndSolos() noexcept;
    bool IsMuted(AssetId sound) const noexcept;
    bool IsSolo(AssetId sound) const noexcept;
    bool HasMutesOrSolos() const noexcept;

    // key의 재생을 짧은 fade로 멈춘다. 오류: 끝난 재생이나 엔진 NotReady, Tryout이 다른 일을 하는
    // 중 Busy.
    Result<void> Stop(uint64 key) noexcept;

    // 월드에 소리를 그린다. 엔진이 바뀌어도 켠 채다.
    void SetShownInWorld(bool shown) noexcept;
    bool IsShownInWorld() const noexcept {
        return shownInWorld_;
    }

    // 감쇠 모양을 그릴 재생이다(0이면 없음).
    void SelectPlayback(uint64 key) noexcept;

private:
    struct Target {
        AudioInspectorSource source = AudioInspectorSource::Automatic;
        AudioEngineSubsystem* audio = nullptr;
        // 같은 주소에 새로 만든 엔진을 가린다.
        uint64 serial = 0;
    };

    void AssetName(AssetId asset, String& out) noexcept override;
    void OwnerNames(ObjectHandle component, String& actor, String& name) noexcept override;

    // 그 종류의 도는 엔진이다(없으면 audio가 null).
    Target FindEngine(AudioInspectorSource source) const noexcept;
    Target ChooseEngine() const noexcept;
    void Watch(const Target& target) noexcept;
    void SetInspecting(bool inspecting) noexcept;
    void SetMetering(bool metering) noexcept;
    // 막 켠 들여다보기가 빈 테이블에서 시작하는지다. 그러면 처음 보는 재생도 이벤트로 적는다.
    bool StartsEmpty() const noexcept;
    void ApplyVisualization() noexcept;

    ShellExtensions* extensions_ = nullptr;
    SoundPreviewPlayer* player_ = nullptr;
    TryoutAudio* tryout_ = nullptr;
    AudioInspectorModel model_;
    AudioInspectorOutput output_;
    Target watched_;
    uint64 watchCount_ = 0;
    AudioInspectorSource source_ = AudioInspectorSource::Automatic;
    uint64 selected_ = 0;
    double updated_ = 0.0;
    // 지난 Tick에 도는 엔진이 있었는지다.
    bool wasLive_ = false;
    // 지난 Tick에 본 엔진의 번호다. 그 뒤에 시작한 엔진을 가린다.
    uint64 tryoutSeen_ = 0;
    uint64 previewSeen_ = 0;
    // 보는 엔진이 패널이 보이는 동안 시작했다.
    bool startedInView_ = false;
    // 켠 뒤 첫 스냅숏을 기다린다. 그 스냅숏에 있는 재생은 이미 돌던 것이다.
    bool awaitingSnapshots_ = false;
    bool paused_ = false;
    bool inspecting_ = false;
    bool metering_ = false;
    bool shownInWorld_ = false;
    // 다음 Tick은 간격을 기다리지 않는다.
    bool updateNow_ = true;
    // 켜지 못했음을 이미 알렸다.
    bool beginFailed_ = false;
    bool updateFailed_ = false;
};

} // namespace rocks::editor
