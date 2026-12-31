#pragma once

#include "AudioAssetKinds.h"
#include "ControlGeneratorEditorRegistration.h"
#include "ControlMixEditorRegistration.h"
#include "ControlPatchEditorRegistration.h"
#include "EditorControlMixes.h"
#include "ImpulseResponseCreation.h"
#include "Inspector/AudioInspectorRegistration.h"
#include "SoundGraphEditorRegistration.h"
#include "SoundPreviewPlayer.h"
#include "TryoutAudio.h"

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>

namespace rocks::editor {

class AssetKindRegistry;
class EditorCommands;
class EditorNotifications;
class MenuRegistry;
class ShellExtensions;

// 오디오 에디터 모듈의 셸 등록이다(Docs/Design/AudioSystem 3.60.5절): 오디오 에셋 종류와 그
// 미리듣기, 사운드 문맥 메뉴, 미리듣기와 편집기의 프레임 확장, SoundGraph, 컨트롤 믹스, 생성기,
// Patch 편집기, Audio Inspector(3.61.5절), Tryout의 게임 소리(3.60c.3절)를 올리고 놓는다. 소유
// 스레드 전용이다.
//
// 사용 예(모듈 Startup·Shutdown):
//   (void)registration.Register({.extensions = shell->Extensions(), .kinds = shell->AssetKinds(),
//                                .commands = shell->Commands(), .menus = shell->Menus(),
//                                .notifications = shell->Notifications(), .modules = loader},
//                               context.Lease());
//   registration.Release();
class AudioEditorRegistration final {
public:
    // 셸 재료다(Release까지 산다).
    struct Shell {
        ShellExtensions& extensions;
        AssetKindRegistry& kinds;
        EditorCommands& commands;
        MenuRegistry& menus;
        EditorNotifications& notifications;
        ModuleLoader& modules;
    };

    explicit AudioEditorRegistration(Allocator& allocator) noexcept;
    ~AudioEditorRegistration() noexcept;

    AudioEditorRegistration(const AudioEditorRegistration&) = delete;
    AudioEditorRegistration& operator=(const AudioEditorRegistration&) = delete;

    // 프레임 확장, Tryout 소리, 편집기, 종류, 메뉴를 올린다. 오류: 두 번 AlreadyExists, 각 등록의
    // 오류(올린 것은 모두 놓는다).
    Result<void> Register(const Shell& shell, ModuleLease lease) noexcept;

    // 메뉴, 종류, 편집기, Tryout 소리, 프레임 확장을 놓는다. 재생과 도는 Tryout을 끝낸다. 올리지
    // 않았으면 할 일이 없다.
    void Release() noexcept;

    bool IsRegistered() const noexcept {
        return registered_;
    }

    SoundPreviewPlayer& Player() noexcept {
        return player_;
    }

    TryoutAudio& Tryout() noexcept {
        return tryout_;
    }

    EditorControlMixes& Mixes() noexcept {
        return mixes_;
    }

    AudioInspectorRegistration& Inspector() noexcept {
        return inspector_;
    }

private:
    Allocator& allocator_;
    SoundPreviewPlayer player_;
    TryoutAudio tryout_;
    EditorControlMixes mixes_;
    SoundGraphEditorRegistration editors_;
    ControlMixEditorRegistration mixEditor_;
    ControlGeneratorEditorRegistration generatorEditors_;
    ControlPatchEditorRegistration patchEditor_;
    AudioInspectorRegistration inspector_;
    AssetKindToken kinds_[AudioAssetKinds::Count];
    MenuOwnerToken menus_;
    ImpulseResponseCreation impulse_;
    MenuOwnerToken volumeMenu_;
    ShellExtensionToken frame_;
    bool registered_ = false;
};

} // namespace rocks::editor
