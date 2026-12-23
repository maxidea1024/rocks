#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>

namespace rocks {

class AudioEngineSubsystem;
class Engine;

} // namespace rocks

namespace rocks::editor {

class ShellExtensions;

// Tryout의 게임 소리다(Docs/Design/AudioSystem 3.60c.3절). 세션마다 새 Engine에 오디오 엔진을
// 넣는다(UE bCreateNewAudioDeviceForPlayInEditor). TryoutPreferences의 enableGameSound가 꺼졌으면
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

    // 에디터가 앞 앱인지다. 뒤로 가면 게임 소리를 audio.unfocused.volume만큼 줄인다.
    void SetForeground(bool foreground) noexcept;

    // 도는 세션의 오디오 엔진이다(없으면 null). 명령은 ShellTryoutHost::RunInSession 안에서만 낸다.
    AudioEngineSubsystem* Audio() const noexcept {
        return audio_;
    }

private:
    void OnStarted(Engine& engine) noexcept;
    void OnEnding(Engine& engine) noexcept;

    ShellExtensions* extensions_ = nullptr;
    AudioEngineSubsystem* audio_ = nullptr;
    bool foreground_ = true;
    ShellExtensionToken token_;
};

} // namespace rocks::editor
