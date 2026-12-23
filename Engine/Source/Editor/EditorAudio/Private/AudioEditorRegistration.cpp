#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioEditorRegistration.h"

#include "EditorAudioLog.h"
#include "SoundPreviewMenu.h"

#include <AudioAssets/AttenuationSettings.generated.h>
#include <AudioAssets/AttenuationSettings.h>
#include <AudioAssets/DialogueLine.generated.h>
#include <AudioAssets/DialogueLine.h>
#include <AudioAssets/DialogueVoice.generated.h>
#include <AudioAssets/DialogueVoice.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <PlatformWindow/Window.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <UiCore/ThemeColors.h>

namespace rocks::editor {

namespace {

struct AudioKindRow {
    TypeId type;
    TextLiteral text;
    ui::VectorImageKey icon;
    // 그 자리에서 들을 수 있는 종류인지다.
    bool preview = false;
    // 새로 만들 수 있는 종류인지다.
    bool create = false;
};

} // namespace

AudioEditorRegistration::AudioEditorRegistration(Allocator& allocator) noexcept
    : player_(allocator), editors_(allocator) {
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
    SoundPreviewPlayer* player = &player_;
    auto frame = shell.extensions.RegisterFrameExtension(
        {.owner = "EditorAudio",
         .update = Delegate<void()>::CreateLambda([this]() noexcept {
             const bool foreground = platform::IsApplicationForeground();
             player_.SetForeground(foreground);
             tryout_.SetForeground(foreground);
             player_.Tick();
             editors_.Tick();
         }),
         .needsFrames = Delegate<bool()>::CreateLambda(
             [this]() noexcept { return player_.NeedsFrames() || editors_.NeedsFrames(); }),
         .detach = Delegate<void()>::CreateLambda([player]() noexcept { player->CloseSession(); }),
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

    const ui::VectorImageKey sound = ui::VectorImageKey::FromPath("AssetBrowser/Sound");
    const ui::VectorImageKey graph = ui::VectorImageKey::FromPath("AssetBrowser/SoundEvent");
    const AudioKindRow rows[KindCount] = {
        {ObjectTypeIdOf<SoundClip>(), Loc("AssetKind.SoundClip", "Sound Clip"), sound, true},
        {ObjectTypeIdOf<SoundGraph>(), Loc("AssetKind.SoundGraph", "Sound Graph"), graph, true,
         true},
        {ObjectTypeIdOf<SoundGraphPatch>(), Loc("AssetKind.SoundGraphPatch", "Sound Graph Patch"),
         graph, false, true},
        {ObjectTypeIdOf<AttenuationSettings>(),
         Loc("AssetKind.AttenuationSettings", "Sound Attenuation"),
         ui::VectorImageKey::FromPath("AssetBrowser/AttenuationSettings"), false},
        {ObjectTypeIdOf<DialogueLine>(), Loc("AssetKind.DialogueLine", "Dialogue Line"), sound,
         true},
        {ObjectTypeIdOf<DialogueVoice>(), Loc("AssetKind.DialogueVoice", "Dialogue Voice"), sound,
         false}};
    for (usize at = 0; at < KindCount; ++at) {
        const AudioKindRow& row = rows[at];
        AssetPreview preview;
        if (row.preview) {
            preview.toggle = Delegate<void(AssetId)>::CreateLambda(
                [player](AssetId asset) noexcept { player->Toggle(asset); });
            preview.isPlaying = Delegate<bool(AssetId)>::CreateLambda(
                [player](AssetId asset) noexcept { return player->IsPlaying(asset); });
        }

        AssetCreator create;
        if (row.create) {
            create = AssetCreator::CreateLambda(
                [this](const AssetCreateArgs& args) noexcept { return editors_.Create(args); });
        }

        auto registered =
            shell.kinds.Register({.type = row.type,
                                  .displayName = Text(row.text),
                                  .icon = row.icon,
                                  .tint = ui::ThemeSlot::AccentPurple,
                                  .categories = AssetCategoryBit(AssetCategory::Audio),
                                  .open = {},
                                  .create = Move(create),
                                  .preview = Move(preview),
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
    registered_ = true;
    return Result<void>::Success();
}

void AudioEditorRegistration::Release() noexcept {
    menus_.Reset();
    for (AssetKindToken& kind : kinds_) {
        kind.Reset();
    }

    // 편집기 창이 재생기를 쓰므로 재생기보다 먼저 놓는다.
    editors_.Release();
    tryout_.Release();
    frame_.Reset();
    player_.Detach();
    registered_ = false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
