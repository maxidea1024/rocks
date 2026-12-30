#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ImpulseResponseCreation.h"

#include "AudioAssetCreate.h"
#include "EditorAudioLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <AudioAssets/ImpulseResponse.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/SiblingAssetPath.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetBrowsingToken.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr StringView ClipMenu = "AssetBrowser.AssetContextMenu.SoundClip";
constexpr StringView ImpulseNameSuffix = "_IR";
constexpr TextLiteral SoundHeadingText = Loc("EditorAudio.Menu.Sound", "Sound");
constexpr TextLiteral CreateImpulseText =
    Loc("EditorAudio.Menu.CreateImpulseResponse", "Create Impulse Response");
constexpr TextLiteral CreateImpulseToolTipText =
    Loc("EditorAudio.Menu.CreateImpulseResponseToolTip",
        "Creates an impulse response asset from the selected sound clip.");
constexpr TextLiteral CreateImpulseFailedText =
    Loc("EditorAudio.CreateImpulseResponseFailed", "The impulse response could not be created");
constexpr TextLiteral NoSourceText =
    Loc("EditorAudio.CreateImpulseResponseNoSource", "The sound clip has no source audio.");

// 열린 clip 패키지의 원본을 푼다. 원본이 없으면 null이다.
Result<SharedPtr<SoundPcm>> ReadOpenedClip(EditorPackageSet& packages, AssetId clip,
                                           Allocator& allocator) noexcept {
    using Output = Result<SharedPtr<SoundPcm>>;
    const EditorPackageInfo* info = packages.Find(clip);
    if (info == nullptr || info->store == nullptr) {
        return Output::Failure(ErrorCode::NotReady);
    }

    ObjectRegistry& registry = packages.Registry();
    auto object = registry.FindChild(packages.Access(), info->package, "");
    if (!object) {
        return Output::Failure(object.Error());
    }

    auto borrowed = registry.Resolve<SoundClip>(packages.Access(), object.Value());
    if (!borrowed) {
        return Output::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Output::Failure(value.Error());
    }

    const SoundClip& sound = *value.Value();
    if (sound.source.format == SoundSourceStorage::None || sound.source.bulk.IsEmpty() ||
        sound.frameCount == 0) {
        return Output::Success({});
    }

    auto bytes = info->store->ReadBulk(sound.source.bulk);
    return bytes ? DecodeSoundClipSource(allocator, sound.source.format, sound.channelCount,
                                         sound.sampleRate, sound.frameCount, bytes.Value())
                 : Output::Failure(bytes.Error());
}

// clip의 원본을 푼다(원본이 없으면 null). 열려 있지 않던 패키지는 다시 닫는다.
Result<SharedPtr<SoundPcm>> ReadClip(EditorPackageSet& packages, AssetId clip,
                                     Allocator& allocator) noexcept {
    using Output = Result<SharedPtr<SoundPcm>>;
    Array<AssetId> before(allocator);
    if (auto listed = packages.CollectOpen(before); !listed) {
        return Output::Failure(listed.Error());
    }

    auto opened = packages.Open(clip);
    Output read =
        opened ? ReadOpenedClip(packages, clip, allocator) : Output::Failure(opened.Error());
    if (auto closed = packages.CloseTemporary(before.View()); !closed) {
        return Output::Failure(read ? closed.Error() : read.Error());
    }

    return read;
}

// 새 임펄스 응답에 표본을 넣는다.
Result<void> FillImpulseResponse(const SoundPcm& pcm, const AssetCreateInitArgs& args) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    Array<uint8> bytes(registry.ObjectAllocator());
    if (auto reserved = bytes.TryReserve(static_cast<usize>(pcm.ChannelCount()) * pcm.FrameCount() *
                                         sizeof(float));
        !reserved) {
        return reserved;
    }

    for (uint32 channel = 0; channel < pcm.ChannelCount(); ++channel) {
        if (auto added = ImpulseResponseSamples::AppendBytes(pcm.Channel(channel), bytes); !added) {
            return added;
        }
    }

    auto bulk = args.packages.StageBulk(args.asset, Move(bytes));
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    auto borrowed = registry.ResolveForWrite<ImpulseResponse>(args.packages.Access(), args.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    ImpulseResponse& impulse = *value.Value();
    impulse.channelCount = pcm.ChannelCount();
    impulse.sampleRate = pcm.SampleRate();
    impulse.frameCount = pcm.FrameCount();
    impulse.samples = bulk.Value();
    return Result<void>::Success();
}

} // namespace

Result<void> ImpulseResponseCreation::Register(const Shell& shell, ModuleLease lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto owner = shell.menus.CreateOwner("EditorAudio.ImpulseResponse", Move(lease));
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    auto added = shell.menus.AddDynamicSection(
        owner.Value(), ClipMenu,
        {.name = MenuSection,
         .heading = Text(SoundHeadingText),
         .insert = {.position = MenuInsertPosition::First}},
        {.menu = MenuDynamicFill::CreateLambda(
             [this](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                 return FillMenu(menu, context);
             })});
    if (!added) {
        return added;
    }

    menu_ = Move(owner.Value());
    extensions_ = &shell.extensions;
    notifications_ = &shell.notifications;
    return Result<void>::Success();
}

void ImpulseResponseCreation::Release() noexcept {
    naming_.Reset();
    menu_.Reset();
    extensions_ = nullptr;
    notifications_ = nullptr;
}

Result<void> ImpulseResponseCreation::FillMenu(ui::MenuBuilder& menu,
                                               const MenuFillContext& context) noexcept {
    const AssetContextMenuContext* selected = context.Find<AssetContextMenuContext>();
    if (selected == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 메뉴는 고른 에셋을 다음 메뉴까지만 빌려 준다.
    auto clips = SharedPtr<Array<AssetId>>::TryMake(allocator_, allocator_);
    if (!clips) {
        return Result<void>::Failure(clips.Error());
    }

    if (auto copied = clips.Value()->TryAppend(selected->assets); !copied) {
        return copied;
    }

    menu.AddEntry(CreateImpulseText,
                  {.execute = Delegate<void()>::CreateLambda(
                       [this, picked = clips.Value(), browsing = selected->browsing]() noexcept {
                           CreateFrom(picked->View(), browsing);
                       }),
                   .icon = ui::VectorImageKey::FromPath("AssetBrowser/ImpulseResponse"),
                   .toolTip = CreateImpulseToolTipText});
    return Result<void>::Success();
}

void ImpulseResponseCreation::CreateFrom(Span<const AssetId> clips,
                                         ShellAssetBrowsing* browsing) noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    Array<AssetId> made(allocator_);
    String folder(allocator_);
    String name(allocator_);
    for (const AssetId clip : clips) {
        Result<void> done = session != nullptr && session->IsOpen()
                                ? SuggestSiblingAssetPath(
                                      *session, clip, {.suffix = ImpulseNameSuffix}, folder, name)
                                : Result<void>::Failure(ErrorCode::NotReady);
        if (done && clips.Size() == 1 && browsing != nullptr) {
            auto begun =
                browsing->BeginCreate({.folder = folder.View(),
                                       .name = name.View(),
                                       .type = ObjectTypeIdOf<ImpulseResponse>(),
                                       .create = AssetCreator::CreateLambda(
                                           [this, clip](const AssetCreateArgs& args) noexcept {
                                               return Create(args, clip);
                                           })});
            if (begun) {
                naming_ = Move(begun.Value());
            } else {
                done = Result<void>::Failure(begun.Error());
            }
        } else if (done) {
            done = folder.TryAppend("/");
            if (done) {
                done = folder.TryAppend(name.View());
            }

            if (done) {
                // 실패는 Create가 알린다.
                if (const Result<AssetId> created = Create(
                        {.path = folder.View(), .type = ObjectTypeIdOf<ImpulseResponse>()}, clip);
                    created) {
                    (void)made.TryPushBack(created.Value());
                }
            }
        }

        if (!done) {
            NotifyFailed(clip, done.Error(), Text::FromValue(ErrorCodeName(done.Error())));
        }
    }

    if (!made.IsEmpty() && browsing != nullptr) {
        (void)browsing->ShowAssets(made.View());
    }
}

Result<AssetId> ImpulseResponseCreation::Create(const AssetCreateArgs& args,
                                                AssetId clip) noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        NotifyFailed(clip, ErrorCode::NotReady,
                     Text::FromValue(ErrorCodeName(ErrorCode::NotReady)));
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    // 만들기 전에 다 읽는다. 만드는 중에는 다른 패키지를 열지 않는다.
    auto pcm = ReadClip(session->Packages(), clip, allocator_);
    if (!pcm) {
        NotifyFailed(clip, pcm.Error(), Text::FromValue(ErrorCodeName(pcm.Error())));
        return Result<AssetId>::Failure(pcm.Error());
    }

    if (!pcm.Value()) {
        NotifyFailed(clip, ErrorCode::NotFound, Text(NoSourceText));
        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    return CreateAudioAsset(
        allocator_, *extensions_, *notifications_,
        {.path = args.path, .type = ObjectTypeIdOf<ImpulseResponse>(), .choice = args.choice},
        AssetCreateInitializer::CreateLambda(
            [samples = pcm.Value()](const AssetCreateInitArgs& init) noexcept {
                return FillImpulseResponse(*samples, init);
            }));
}

void ImpulseResponseCreation::NotifyFailed(AssetId clip, ErrorCode error, Text detail) noexcept {
    Log::Error(LogEditorAudio, "An impulse response of {Asset} could not be created ({Error})",
               clip, ErrorCodeName(error));
    if (notifications_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(CreateImpulseFailedText);
    info.subText = Move(detail);
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_->AddShowLogLink(info);
    (void)notifications_->Add(Move(info));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
