#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioEditorRegistration.h"

#include "AudioAssetCreate.h"
#include "EditorAudioLog.h"
#include "SoundPreviewMenu.h"
#include "TryoutVolumeMenu.h"

#include <AudioAssets/AttenuationSettings.generated.h>
#include <AudioAssets/AttenuationSettings.h>
#include <AudioAssets/DialogueLine.generated.h>
#include <AudioAssets/DialogueLine.h>
#include <AudioAssets/DialogueVoice.generated.h>
#include <AudioAssets/DialogueVoice.h>
#include <AudioAssets/Modulation/ControlAdEnvelope.generated.h>
#include <AudioAssets/Modulation/ControlAdEnvelope.h>
#include <AudioAssets/Modulation/ControlAdditiveParameter.generated.h>
#include <AudioAssets/Modulation/ControlAdditiveParameter.h>
#include <AudioAssets/Modulation/ControlBipolarParameter.generated.h>
#include <AudioAssets/Modulation/ControlBipolarParameter.h>
#include <AudioAssets/Modulation/ControlBus.generated.h>
#include <AudioAssets/Modulation/ControlBus.h>
#include <AudioAssets/Modulation/ControlEnvelopeFollower.generated.h>
#include <AudioAssets/Modulation/ControlEnvelopeFollower.h>
#include <AudioAssets/Modulation/ControlFilterFrequencyParameter.generated.h>
#include <AudioAssets/Modulation/ControlFilterFrequencyParameter.h>
#include <AudioAssets/Modulation/ControlFrequencyParameter.generated.h>
#include <AudioAssets/Modulation/ControlFrequencyParameter.h>
#include <AudioAssets/Modulation/ControlHighPassParameter.generated.h>
#include <AudioAssets/Modulation/ControlHighPassParameter.h>
#include <AudioAssets/Modulation/ControlLfo.generated.h>
#include <AudioAssets/Modulation/ControlLfo.h>
#include <AudioAssets/Modulation/ControlLowPassParameter.generated.h>
#include <AudioAssets/Modulation/ControlLowPassParameter.h>
#include <AudioAssets/Modulation/ControlMix.generated.h>
#include <AudioAssets/Modulation/ControlMix.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/Modulation/ControlParameter.h>
#include <AudioAssets/Modulation/ControlPatch.generated.h>
#include <AudioAssets/Modulation/ControlPatch.h>
#include <AudioAssets/Modulation/ControlScaledParameter.generated.h>
#include <AudioAssets/Modulation/ControlScaledParameter.h>
#include <AudioAssets/Modulation/ControlVolumeParameter.generated.h>
#include <AudioAssets/Modulation/ControlVolumeParameter.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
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
    // 모듈레이션 종류인지다. New Asset 메뉴에서 Audio 아래 Modulation에 모은다.
    bool modulation = false;
    // 레벨 viewport에 끌어 놓을 수 있는 소리인지다. AmbientSound를 만든다(3.63.13절).
    bool placeable = false;
};

constexpr TextLiteral ModulationMenuText = Loc("AssetKind.ModulationMenu", "Modulation");

// 모듈레이션 종류의 행이다(모두 만들 수 있다).
AudioKindRow ModulationRow(TypeId type, TextLiteral text, ui::VectorImageKey icon) noexcept {
    return {.type = type, .text = text, .icon = icon, .create = true, .modulation = true};
}

} // namespace

AudioEditorRegistration::AudioEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), player_(allocator), mixes_(allocator), editors_(allocator),
      mixEditor_(allocator), generatorEditors_(allocator), patchEditor_(allocator),
      inspector_(allocator) {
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

    const ui::VectorImageKey sound = ui::VectorImageKey::FromPath("AssetBrowser/Sound");
    const ui::VectorImageKey graph = ui::VectorImageKey::FromPath("AssetBrowser/SoundEvent");
    const ui::VectorImageKey generator =
        ui::VectorImageKey::FromPath("AssetBrowser/ControlGenerator");
    const ui::VectorImageKey parameter =
        ui::VectorImageKey::FromPath("AssetBrowser/ControlParameter");
    const AudioKindRow rows[KindCount] = {
        {.type = ObjectTypeIdOf<SoundClip>(),
         .text = Loc("AssetKind.SoundClip", "Sound Clip"),
         .icon = sound,
         .preview = true,
         .placeable = true},
        {.type = ObjectTypeIdOf<SoundGraph>(),
         .text = Loc("AssetKind.SoundGraph", "Sound Graph"),
         .icon = graph,
         .preview = true,
         .create = true,
         .placeable = true},
        {ObjectTypeIdOf<SoundGraphPatch>(), Loc("AssetKind.SoundGraphPatch", "Sound Graph Patch"),
         graph, false, true},
        {ObjectTypeIdOf<AttenuationSettings>(),
         Loc("AssetKind.AttenuationSettings", "Sound Attenuation"),
         ui::VectorImageKey::FromPath("AssetBrowser/AttenuationSettings"), false},
        {ObjectTypeIdOf<DialogueLine>(), Loc("AssetKind.DialogueLine", "Dialogue Line"), sound,
         true},
        {ObjectTypeIdOf<DialogueVoice>(), Loc("AssetKind.DialogueVoice", "Dialogue Voice"), sound,
         false},
        ModulationRow(ObjectTypeIdOf<ControlBus>(), Loc("AssetKind.ControlBus", "Control Bus"),
                      ui::VectorImageKey::FromPath("AssetBrowser/ControlBus")),
        ModulationRow(ObjectTypeIdOf<ControlMix>(), Loc("AssetKind.ControlMix", "Control Mix"),
                      ui::VectorImageKey::FromPath("AssetBrowser/ControlMix")),
        ModulationRow(ObjectTypeIdOf<ControlPatch>(),
                      Loc("AssetKind.ControlPatch", "Control Patch"),
                      ui::VectorImageKey::FromPath("AssetBrowser/ControlPatch")),
        ModulationRow(ObjectTypeIdOf<ControlLfo>(), Loc("AssetKind.ControlLfo", "Control LFO"),
                      generator),
        ModulationRow(ObjectTypeIdOf<ControlAdEnvelope>(),
                      Loc("AssetKind.ControlAdEnvelope", "Control AD Envelope"), generator),
        ModulationRow(ObjectTypeIdOf<ControlEnvelopeFollower>(),
                      Loc("AssetKind.ControlEnvelopeFollower", "Control Envelope Follower"),
                      generator),
        ModulationRow(ObjectTypeIdOf<ControlParameter>(),
                      Loc("AssetKind.ControlParameter", "Control Parameter"), parameter),
        ModulationRow(ObjectTypeIdOf<ControlVolumeParameter>(),
                      Loc("AssetKind.ControlVolumeParameter", "Control Volume Parameter"),
                      parameter),
        ModulationRow(ObjectTypeIdOf<ControlFrequencyParameter>(),
                      Loc("AssetKind.ControlFrequencyParameter", "Control Frequency Parameter"),
                      parameter),
        ModulationRow(
            ObjectTypeIdOf<ControlFilterFrequencyParameter>(),
            Loc("AssetKind.ControlFilterFrequencyParameter", "Control Filter Frequency Parameter"),
            parameter),
        ModulationRow(ObjectTypeIdOf<ControlLowPassParameter>(),
                      Loc("AssetKind.ControlLowPassParameter", "Control Low Pass Parameter"),
                      parameter),
        ModulationRow(ObjectTypeIdOf<ControlHighPassParameter>(),
                      Loc("AssetKind.ControlHighPassParameter", "Control High Pass Parameter"),
                      parameter),
        ModulationRow(ObjectTypeIdOf<ControlBipolarParameter>(),
                      Loc("AssetKind.ControlBipolarParameter", "Control Bipolar Parameter"),
                      parameter),
        ModulationRow(ObjectTypeIdOf<ControlAdditiveParameter>(),
                      Loc("AssetKind.ControlAdditiveParameter", "Control Additive Parameter"),
                      parameter),
        ModulationRow(ObjectTypeIdOf<ControlScaledParameter>(),
                      Loc("AssetKind.ControlScaledParameter", "Control Scaled Parameter"),
                      parameter)};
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
        if (row.modulation) {
            EditorNotifications* notifications = &shell.notifications;
            ShellExtensions* extensions = &shell.extensions;
            create = AssetCreator::CreateLambda(
                [this, extensions, notifications](const AssetCreateArgs& args) noexcept {
                    return CreateAudioAsset(allocator_, *extensions, *notifications, args);
                });
        } else if (row.create) {
            create = AssetCreator::CreateLambda(
                [this](const AssetCreateArgs& args) noexcept { return editors_.Create(args); });
        }

        const AssetPlacement placement =
            row.placeable
                ? AssetPlacement{.actor = ObjectTypeIdOf<AmbientSound>(), .rootField = "sound"}
                : AssetPlacement{};
        auto registered =
            shell.kinds.Register({.type = row.type,
                                  .displayName = Text(row.text),
                                  .icon = row.icon,
                                  .tint = ui::ThemeSlot::AccentPurple,
                                  .categories = AssetCategoryBit(AssetCategory::Audio),
                                  .open = {},
                                  .create = Move(create),
                                  .createMenu = row.modulation ? Text(ModulationMenuText) : Text(),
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
