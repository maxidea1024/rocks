#pragma once

#include "EditorSoundPreparer.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Engine/Engine.h>
#include <EngineAudio/AudioPlayback.h>
#include <Object/AssetId.h>

namespace rocks {

class AudioEngineSubsystem;
class ModuleLoader;

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;
class EditorNotifications;
class ShellExtensions;

// 에디터의 사운드 미리듣기다(Docs/Design/AudioSystem 3.60.5절 — UE
// UEditorEngine::PlayPreviewSound). 한 번에 하나만 재생한다. 자기 Engine 하나를 쥐므로 버스·동시
// 발음·믹스 상태가 Tryout과 나뉜다. Engine은 첫 재생 때 만든다. 에디터를 켜는 것만으로 오디오
// 장치를 열지 않는다.
//
// 사용 예(기능 모듈 — 프레임 확장과 종류 미리듣기에 잇는다):
//   SoundPreviewPlayer player(allocator);
//   player.Attach({.extensions = extensions, .notifications = notifications, .modules = loader});
//   player.Toggle(asset);      // Space 키·타일 단추
//   player.Tick();             // 셸 프레임마다
//   player.CloseSession();     // 셸이 떨어지기 직전
//
// 실패는 이 클래스가 셸 알림으로 띄운다. UI 스레드 전용이다.
class SoundPreviewPlayer final {
public:
    // 셸 재료다(Detach까지 산다).
    struct Shell {
        ShellExtensions& extensions;
        EditorNotifications& notifications;
        ModuleLoader& modules;
    };

    explicit SoundPreviewPlayer(Allocator& allocator) noexcept;
    ~SoundPreviewPlayer() noexcept;

    SoundPreviewPlayer(const SoundPreviewPlayer&) = delete;
    SoundPreviewPlayer& operator=(const SoundPreviewPlayer&) = delete;

    void Attach(const Shell& shell) noexcept;
    // CloseSession 뒤 셸 재료를 놓는다.
    void Detach() noexcept;

    // asset이 재생 중이면 멈추고 아니면 처음부터 재생한다.
    void Toggle(AssetId asset) noexcept;
    // 앞 재생을 멈추고 asset을 처음부터 재생한다.
    void Play(AssetId asset) noexcept;
    // 재생을 짧은 fade로 멈춘다(없으면 할 일이 없다).
    void Stop() noexcept;

    bool IsPlaying(AssetId asset) const noexcept {
        return playing_ != AssetId{} && playing_ == asset;
    }

    // 재생 중인 에셋이다(없으면 null id).
    AssetId Playing() const noexcept {
        return playing_;
    }

    // 재생 중인 사운드의 handle이다(없으면 무효). 다시 시작하면 바뀐다.
    PlaybackHandle Handle() const noexcept {
        return handle_;
    }

    // asset의 이름이다(논리 경로의 끝 — 색인에 없으면 id).
    Text NameOf(AssetId asset) const noexcept;

    // 재생 중이거나 사라지는 소리가 남았으면 엔진 프레임 하나를 돈다.
    void Tick() noexcept;
    bool NeedsFrames() const noexcept;

    // 재생과 Engine을 끝내고 쥔 스냅숏을 놓는다. 셸 에셋 세션이 부서지기 전에 부른다. 다음
    // 재생이 다시 만든다.
    void CloseSession() noexcept;

    // 만든 Engine의 오디오 서브시스템이다(없으면 null — 시험).
    AudioEngineSubsystem* Audio() const noexcept;

private:
    Result<void> StartEngine(EditorAssetSession& session) noexcept;
    void HandleEnded() noexcept;
    void NotifyPrepareFailed(AssetId asset, const EditorSoundFailure& failure) noexcept;
    // reason은 {Detail} 하나를 쓰는 문구다.
    void NotifyFailed(AssetId asset, TextLiteral reason, StringView detail) noexcept;
    // 알림을 띄운다(제목은 재생하지 못한 에셋, 아랫줄은 까닭).
    void Notify(AssetId asset, Text&& reason) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    ModuleLoader* modules_ = nullptr;
    EditorSoundPreparer preparer_;
    EngineSubsystemType subsystems_[1]{};
    UniquePtr<Engine> engine_;
    AssetId playing_{};
    PlaybackHandle handle_;
    // 엔진 프레임 안에서 받은 끝 이벤트다(프레임이 끝난 뒤 처리한다).
    PlaybackEndReason endReason_ = PlaybackEndReason::None;
    bool ended_ = false;
};

} // namespace rocks::editor
