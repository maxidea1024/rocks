#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBlendCreate.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"

#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace animation_blend_create {

constexpr TextLiteral PickSkeletonText =
    Loc("AnimationBlendEditor.Create.PickSkeleton", "Pick Skeleton",
        {.note = "Title of the dialog that asks for the skeleton of a new animation blend."});
constexpr TextLiteral CreateFailedText =
    Loc("AnimationBlendEditor.Create.Failed", "The animation blend could not be created");
constexpr TextLiteral MissingSkeletonText =
    Loc("AnimationBlendEditor.Create.MissingSkeleton", "The skeleton no longer exists.");

// 스켈레톤을 고르는 동안 기억하는 것이다. 창이 닫힐 때까지 산다.
struct Request {
    Request(const AnimationBlendCreateServices& shell, const AssetCreationStart& start,
            uint32 axes) noexcept
        : services(shell), browsing(start.browsing), folder(shell.allocator), axisCount(axes) {
    }

    AnimationBlendCreateServices services;
    ShellAssetBrowsing& browsing;
    String folder;
    uint32 axisCount = 0;
};

void NotifyFailed(const AnimationBlendCreateServices& services, ErrorCode error,
                  Text&& reason) noexcept {
    ui::NotificationInfo info(services.allocator);
    info.text = Text(CreateFailedText);
    info.subText = reason.IsEmpty() ? Text::FromValue(ErrorCodeName(error)) : Move(reason);
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)services.notifications.AddShowLogLink(info);
    // 띄우지 못하면 Add가 까닭을 남긴다.
    (void)services.notifications.Add(Move(info));
}

// 고른 스켈레톤으로 이름 짓기를 시작한다.
void BeginNaming(const Request& request, AssetId skeleton) noexcept {
    const AnimationBlendCreateServices services = request.services;
    const uint32 axisCount = request.axisCount;
    const auto begun = request.browsing.BeginCreate(
        {.folder = request.folder.View(),
         .name = NewAnimationBlendName(axisCount),
         .type = ObjectTypeIdOf<AnimationBlend>(),
         .create = AssetCreator::CreateLambda(
             [services, skeleton, axisCount](const AssetCreateArgs& args) noexcept {
                 return CreateAnimationBlend(services, args, skeleton, axisCount);
             })});
    if (!begun) {
        Log::Error(LogEditorAnimation,
                   "A new animation blend could not be named in {Folder} ({Error})",
                   request.folder.View(), ErrorCodeName(begun.Error()));
        NotifyFailed(services, begun.Error(), {});
    }
}

Result<void> FillBlend(const AssetCreateInitArgs& args, ObjectHandle skeleton,
                       uint32 axisCount) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    const ObjectAccessContext access = args.packages.Access();
    return WriteObject<AnimationBlend>(
        registry, access, args.object, [&](AnimationBlend& blend) noexcept {
            auto ready = InitializeAnimationBlend(blend, axisCount);
            return ready ? registry.SetReference(access, args.object, blend.skeleton, skeleton)
                         : Move(ready);
        });
}

} // namespace animation_blend_create

void BeginAnimationBlendCreate(const AnimationBlendCreateServices& services,
                               const AssetCreationStart& start, uint32 axisCount) noexcept {
    using namespace animation_blend_create;
    auto request = SharedPtr<Request>::TryMake(services.allocator, services, start, axisCount);
    Result<void> opened = request ? request.Value()->folder.TryAssign(start.folder)
                                  : Result<void>::Failure(request.Error());
    if (opened) {
        const TypeId skeletons[] = {ObjectTypeIdOf<Skeleton>()};
        opened = start.browsing.OpenAssetPicker(
            start.owner, {.title = Text(PickSkeletonText),
                          .config = {.types = skeletons,
                                     .selection = AssetPickerSelectionMode::Single,
                                     .view = AssetPickerViewMode::List},
                          .onChosen = AssetPickerCallback::CreateLambda(
                              [asked = request.Value()](Span<const AssetId> chosen) noexcept {
                                  if (!chosen.IsEmpty()) {
                                      BeginNaming(*asked, chosen[0]);
                                  }
                              })});
    }

    if (!opened) {
        Log::Error(LogEditorAnimation, "The skeleton picker could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        NotifyFailed(services, opened.Error(), {});
    }
}

Result<AssetId> CreateAnimationBlend(const AnimationBlendCreateServices& services,
                                     const AssetCreateArgs& args, AssetId skeleton,
                                     uint32 axisCount) noexcept {
    using namespace animation_blend_create;
    EditorAssetSession* session = services.extensions.AssetSession();
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogEditorAnimation,
                   "'{Path}' could not be created without an open editor asset session", args.path);
        NotifyFailed(services, ErrorCode::NotReady, {});
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    const auto opened = OpenAssetObject(session->Packages(), skeleton);
    if (!opened) {
        Log::Error(LogEditorAnimation, "'{Path}' could not open its skeleton {Skeleton} ({Error})",
                   args.path, skeleton, ErrorCodeName(opened.Error()));
        NotifyFailed(services, opened.Error(),
                     opened.Error() == ErrorCode::NotFound ? Text(MissingSkeletonText) : Text());
        return Result<AssetId>::Failure(opened.Error());
    }

    AssetOperationReport report(services.allocator);
    const auto created =
        session->CreateAsset(args.path, ObjectTypeIdOf<AnimationBlend>(),
                             AssetCreateInitializer::CreateLambda(
                                 [&opened, axisCount](const AssetCreateInitArgs& init) noexcept {
                                     return FillBlend(init, opened.Value(), axisCount);
                                 }),
                             report);
    if (created) {
        return Result<AssetId>::Success(report.id);
    }

    Log::Error(LogEditorAnimation, "'{Path}' could not be created ({Error}, {Diagnostic})",
               args.path, ErrorCodeName(created.Error()),
               AssetDiagnosticName(report.diagnostic.code));
    NotifyFailed(services, created.Error(), {});
    return Result<AssetId>::Failure(created.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
