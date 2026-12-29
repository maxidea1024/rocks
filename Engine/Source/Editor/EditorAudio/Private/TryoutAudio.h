#pragma once

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>

namespace rocks {

class AudioEngineSubsystem;
class Engine;

} // namespace rocks

namespace rocks::editor {

class ShellExtensions;

// Tryout의 게임 소리다(Docs/Design/AudioSystem 3.60c.3절). 세션마다 새 Engine에 오디오 엔진을
// 넣는다(UE bCreateNewAudioDeviceForPlayInEditor). TryoutPlaySettings의 enableGameSound가 꺼졌으면
// 그 엔진의 소리만 끈다. 미리듣기 엔진과는 따로다. UI 스레드 전용이다.
//
// 플레이어가 여럿이면 게임마다 오디오 엔진이 하나씩이다(Docs/Design/RocksStrata 57.4절 8). 음량과
// 음소거는 모든 게임에 한다. soloAudioInFirstPlayer가 켜졌으면 주 플레이어만 소리를 낸다. 하나만
// 보는 화면(Audio Inspector)은 주 플레이어의 엔진을 본다.
//
// 사용 예(기능 모듈 — 프레임 확장에 잇는다):
//   (void)tryout.Register(extensions, lease);
//   tryout.SetForeground(platform::IsApplicationForeground());   // 셸 프레임마다
//   tryout.Release();
class TryoutAudio final {
public:
    TryoutAudio() noexcept = default;
    ~TryoutAudio() noexcept {
        Release();
    }

    TryoutAudio(const TryoutAudio&) = delete;
    TryoutAudio& operator=(const TryoutAudio&) = delete;

    // Tryout 확장을 등록한다. extensions는 Release까지 산다. 오류: 두 번 AlreadyExists, 등록의
    // 오류.
    Result<void> Register(ShellExtensions& extensions, const ModuleLease& lease) noexcept;
    // 도는 세션을 끝내고 등록을 놓는다. 등록하지 않았으면 할 일이 없다.
    void Release() noexcept;

    // 게임이 시작해 오디오 엔진이 준비되면 게임마다 한 번 부른다. 세션 문맥 안이라 명령을 바로 내도
    // 된다. 빈 값이면 부르지 않는다.
    void SetStartHandler(Delegate<void(AudioEngineSubsystem&)>&& handler) noexcept {
        startHandler_ = Move(handler);
    }

    // 에디터가 앞 앱인지다. 뒤로 가면 게임 소리를 audio.unfocused.volume만큼 줄인다.
    void SetForeground(bool foreground) noexcept;

    // 주 플레이어의 오디오 엔진이다(없으면 null). 소리를 바꾸는 명령은
    // ShellTryoutHost::RunInSession 안에서만 낸다. 값 읽기와 진단 요청(들여다보기, 버스 재기, 출력
    // 듣기, 끄고 하나만 듣기, 월드 표시)은 게임 코드를 부르지 않으므로 세션 프레임 밖의 UI
    // 스레드에서 바로 해도 된다.
    AudioEngineSubsystem* Audio() const noexcept {
        return games_[0].audio;
    }

    // 소리를 내는 첫 게임의 오디오 엔진이다(하나도 없으면 null). 주 플레이어의 것을 만들지 못했어도
    // 나머지 게임에는 소리가 있을 수 있다.
    AudioEngineSubsystem* AnyAudio() const noexcept;

    // engine에 넣은 오디오 엔진이다(이 확장의 게임이 아니거나 만들지 못했으면 null).
    AudioEngineSubsystem* AudioOf(const Engine& engine) const noexcept;

    // 도는 세션의 음량 배수와 음소거다(UE GetTransientPrimaryVolume·IsAudioDeviceMuted). 세션마다
    // 처음부터다: 음량 1, 음소거는 enableGameSound가 꺼졌을 때만.
    float Volume() const noexcept {
        return volume_;
    }

    bool IsMuted() const noexcept {
        return muted_;
    }

    // 음량 [0, 1]과 음소거를 함께 정한다. 음소거해도 음량은 기억한다. 오류면 앞 값이 남는다: 범위
    // 밖 InvalidArgument, 도는 세션 없음 NotReady, 세션이 바쁨 Busy.
    Result<void> SetVolume(float volume, bool muted) noexcept;

    Result<void> SetMuted(bool muted) noexcept {
        return SetVolume(volume_, muted);
    }

    // 주 플레이어의 Engine이다(없으면 null). World의 이름을 읽는 데 쓴다.
    Engine* RunningEngine() const noexcept {
        return games_[0].engine;
    }

    // 시작한 세션의 번호다. Play마다 오른다(플레이어가 여럿이어도 한 번). 0은 시작한 적이 없다.
    uint64 SessionSerial() const noexcept {
        return sessionSerial_;
    }

private:
    // 도는 게임 하나다.
    struct Game {
        Engine* engine = nullptr;
        AudioEngineSubsystem* audio = nullptr;
    };

    // 지금 음량을 그 게임에 건다. 게임의 세션 문맥 안에서 부른다.
    void ApplyVolume(const Game& game, float volume, bool muted) const noexcept;
    void OnStarted(Engine& engine) noexcept;
    void OnEnding(Engine& engine) noexcept;

    ShellExtensions* extensions_ = nullptr;
    // 시작한 차례다. 0이 주 플레이어다. 모두 끝날 때까지 자리를 옮기지 않는다.
    Game games_[TryoutMaxPlayers]{};
    usize started_ = 0;
    uint64 sessionSerial_ = 0;
    float volume_ = 1.0f;
    bool muted_ = false;
    // 주 플레이어만 소리를 낸다.
    bool solo_ = false;
    bool foreground_ = true;
    Delegate<void(AudioEngineSubsystem&)> startHandler_;
    ShellExtensionToken token_;
};

} // namespace rocks::editor
