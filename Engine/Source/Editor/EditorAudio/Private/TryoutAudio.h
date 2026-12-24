#pragma once

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Move.h>
#include <Core/Result.h>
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

    // 세션이 시작해 오디오 엔진이 준비되면 한 번 부른다. 세션 문맥 안이라 명령을 바로 내도 된다. 빈
    // 값이면 부르지 않는다.
    void SetStartHandler(Delegate<void(AudioEngineSubsystem&)>&& handler) noexcept {
        started_ = Move(handler);
    }

    // 에디터가 앞 앱인지다. 뒤로 가면 게임 소리를 audio.unfocused.volume만큼 줄인다.
    void SetForeground(bool foreground) noexcept;

    // 도는 세션의 오디오 엔진이다(없으면 null). 소리를 바꾸는 명령은 ShellTryoutHost::RunInSession
    // 안에서만 낸다. 값 읽기와 진단 요청(들여다보기, 버스 재기, 출력 듣기, 끄고 하나만 듣기, 월드
    // 표시)은 게임 코드를 부르지 않으므로 세션 프레임 밖의 UI 스레드에서 바로 해도 된다.
    AudioEngineSubsystem* Audio() const noexcept {
        return audio_;
    }

    // 도는 세션의 Engine이다(없으면 null). World의 이름을 읽는 데 쓴다.
    Engine* RunningEngine() const noexcept {
        return engine_;
    }

    // 시작한 세션의 번호다. 세션마다 오른다. 0은 시작한 적이 없다.
    uint64 SessionSerial() const noexcept {
        return sessionSerial_;
    }

private:
    void OnStarted(Engine& engine) noexcept;
    void OnEnding(Engine& engine) noexcept;

    ShellExtensions* extensions_ = nullptr;
    AudioEngineSubsystem* audio_ = nullptr;
    Engine* engine_ = nullptr;
    uint64 sessionSerial_ = 0;
    bool foreground_ = true;
    Delegate<void(AudioEngineSubsystem&)> started_;
    ShellExtensionToken token_;
};

} // namespace rocks::editor
