#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioEditorRegistration.h"

#include "AudioAssetCreate.h"
#include "AudioAssetKinds.h"
#include "EditorAudioLog.h"
#include "SoundPreviewMenu.h"
#include "TryoutVolumeMenu.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EngineAudio/AmbientSound.generated.h>
#include <EngineAudio/AmbientSound.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <PlatformWindow/Window.h>
#include <UiCore/ThemeColors.h>

namespace rocks::editor {

AudioEditorRegistration::AudioEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), player_(allocator), mixes_(allocator), editors_(allocator),
      mixEditor_(allocator), generatorEditors_(allocator), patchEditor_(allocator),
      inspector_(allocator), impulse_(allocator) {
}

AudioEditorRegistration::~AudioEditorRegistration() noexcept {
    Release();
}

Result<void> AudioEditorRegistration::Register(const Shell& shell, ModuleLease lease) noexcept {
    if (registered_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    player_.Attach({.extensions = shell.extensions,
                    .notifications = shell.notifications,
                    .modules = shell.modules});
    mixes_.Attach({.extensions = shell.extensions,
                   .notifications = shell.notifications,
                   .player = player_,
                   .tryout = tryout_});
    SoundPreviewPlayer* player = &player_;
    auto frame = shell.extensions.RegisterFrameExtension(
        {.owner = "EditorAudio",
         .update = Delegate<void()>::CreateLambda([this]() noexcept {
             const bool foreground = platform::IsApplicationForeground();
             player_.SetForeground(foreground);
             tryout_.SetForeground(foreground);
             // 고친 값을 이번 엔진 프레임이 싣게 먼저 한다.
             mixes_.Tick();
             player_.Tick();
             editors_.Tick();
             generatorEditors_.Tick();
             patchEditor_.Tick();
             // 이번 엔진 프레임의 스냅숏을 보인다.
             inspector_.Tick();
         }),
         .needsFrames = Delegate<bool()>::CreateLambda([this]() noexcept {
             return player_.NeedsFrames() || mixes_.NeedsFrames() || editors_.NeedsFrames() ||
                    inspector_.NeedsFrames();
         }),
         .detach = Delegate<void()>::CreateLambda([this]() noexcept {
             mixes_.CloseSession();
             player_.CloseSession();
         }),
         .lease = lease});
    if (!frame) {
        Log::Error(LogEditorAudio, "The sound preview could not be registered ({Error})",
                   ErrorCodeName(frame.Error()));
        Release();
        return Result<void>::Failure(frame.Error());
    }

    frame_ = Move(frame.Value());
    if (auto tryout = tryout_.Register(shell.extensions, lease); !tryout) {
        Log::Error(LogEditorAudio, "The Tryout game sound could not be registered ({Error})",
                   ErrorCodeName(tryout.Error()));
        Release();
        return tryout;
    }

    if (auto editors = editors_.Register({.extensions = shell.extensions,
                                          .kinds = shell.kinds,
                                          .commands = shell.commands,
                                          .menus = shell.menus,
                                          .notifications = shell.notifications,
                                          .player = player_},
                                         lease);
        !editors) {
        Release();
        return editors;
    }

    if (auto mixEditor = mixEditor_.Register({.extensions = shell.extensions,
                                              .commands = shell.commands,
                                              .menus = shell.menus,
                                              .notifications = shell.notifications,
                                              .mixes = mixes_},
                                             lease);
        !mixEditor) {
        Release();
        return mixEditor;
    }

    if (auto generators = generatorEditors_.Register(shell.extensions, lease); !generators) {
        Release();
        return generators;
    }

    if (auto patches = patchEditor_.Register(shell.extensions, lease); !patches) {
        Release();
        return patches;
    }

    if (auto inspector = inspector_.Register(
            {.extensions = shell.extensions, .player = player_, .tryout = tryout_}, lease);
        !inspector) {
        Release();
        return inspector;
    }

    const AudioAssetKinds kinds;
    for (usize at = 0; at < AudioAssetKinds::Count; ++at) {
        const AudioAssetKind& row = kinds.All()[at];
        AssetPreview preview;
        if (row.preview) {
            preview.toggle = Delegate<void(AssetId)>::CreateLambda(
                [player](AssetId asset) noexcept { player->Toggle(asset); });
            preview.isPlaying = Delegate<bool(AssetId)>::CreateLambda(
                [player](AssetId asset) noexcept { return player->IsPlaying(asset); });
        }

        AssetCreator create;
        if (row.creation == AudioAssetCreation::Defaults) {
            EditorNotifications* notifications = &shell.notifications;
            ShellExtensions* extensions = &shell.extensions;
            create = AssetCreator::CreateLambda(
                [this, extensions, notifications](const AssetCreateArgs& args) noexcept {
                    return CreateAudioAsset(allocator_, *extensions, *notifications, args);
                });
        } else if (row.creation == AudioAssetCreation::Graph) {
            create = AssetCreator::CreateLambda(
                [this](const AssetCreateArgs& args) noexcept { return editors_.Create(args); });
        }

        const AssetPlacement placement =
            row.placeable
                ? AssetPlacement{.actor = ObjectTypeIdOf<AmbientSound>(), .rootField = "sound"}
                : AssetPlacement{};
        auto registered = shell.kinds.Register(
            {.type = row.type,
             .displayName = Text(row.text),
             .icon = row.icon,
             .tint = ui::ThemeSlot::AccentPurple,
             .categories = AssetCategoryBit(AssetCategory::Audio),
             .open = {},
             .create = Move(create),
             .createMenu = row.menu != nullptr ? Text(*row.menu) : Text(),
             .createSection = row.section != nullptr ? Text(*row.section) : Text(),
             .preview = Move(preview),
             .placement = placement,
             .lease = lease});
        if (!registered) {
            Log::Error(LogEditorAudio, "The {Kind} asset kind could not be registered ({Error})",
                       Text(row.text).SourcePattern(), ErrorCodeName(registered.Error()));
            Release();
            return Result<void>::Failure(registered.Error());
        }

        kinds_[at] = Move(registered.Value());
    }

    auto menus = RegisterSoundPreviewMenus(shell.menus, player_, lease);
    if (!menus) {
        Log::Error(LogEditorAudio, "The sound context menus could not be registered ({Error})",
                   ErrorCodeName(menus.Error()));
        Release();
        return Result<void>::Failure(menus.Error());
    }

    menus_ = Move(menus.Value());
    if (auto impulse = impulse_.Register({.extensions = shell.extensions,
                                          .menus = shell.menus,
                                          .notifications = shell.notifications},
                                         lease);
        !impulse) {
        Log::Error(LogEditorAudio, "The impulse response menu could not be registered ({Error})",
                   ErrorCodeName(impulse.Error()));
        Release();
        return impulse;
    }

    auto volumeMenu = RegisterTryoutVolumeMenu(shell.menus, tryout_, allocator_, lease);
    if (!volumeMenu) {
        Log::Error(LogEditorAudio, "The Tryout volume menu could not be registered ({Error})",
                   ErrorCodeName(volumeMenu.Error()));
        Release();
        return Result<void>::Failure(volumeMenu.Error());
    }

    volumeMenu_ = Move(volumeMenu.Value());
    registered_ = true;
    return Result<void>::Success();
}

void AudioEditorRegistration::Release() noexcept {
    volumeMenu_.Reset();
    impulse_.Release();
    menus_.Reset();
    for (AssetKindToken& kind : kinds_) {
        kind.Reset();
    }

    // 편집기 창이 재생기를 쓰므로 재생기보다 먼저 놓는다.
    editors_.Release();
    mixEditor_.Release();
    generatorEditors_.Release();
    patchEditor_.Release();
    inspector_.Release();
    tryout_.Release();
    frame_.Reset();
    mixes_.Detach();
    player_.Detach();
    registered_ = false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
