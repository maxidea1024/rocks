#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonAssetCreate.h"

#include "AssetObject.h"
#include "EditorAnimationLog.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetBrowsingToken.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace skeleton_asset_create {

constexpr TextLiteral PickSkeletonText =
    Loc("EditorAnimation.Create.PickSkeleton", "Pick Skeleton",
        {.note = "Title of the dialog that asks for the skeleton of a new animation asset."});
constexpr TextLiteral MissingSkeletonText =
    Loc("EditorAnimation.Create.MissingSkeleton", "The skeleton no longer exists.");

// 스켈레톤을 고르고 이름을 짓는 동안 기억하는 것이다.
struct Request {
    Request(const SkeletonAssetCreateServices& shell, const AssetCreationStart& start,
            SkeletonAssetKind&& made) noexcept
        : services(shell), browsing(start.browsing), folder(shell.allocator), kind(Move(made)) {
    }

    SkeletonAssetCreateServices services;
    ShellAssetBrowsing& browsing;
    String folder;
    SkeletonAssetKind kind;
};

// 등록이 끝난 뒤에 남은 메뉴나 창이 불렀다.
void LogEnded(StringView name) noexcept {
    Log::Warning(LogEditorAnimation, "{Name} is not created because its editor has ended", name);
}

// 고른 스켈레톤으로 이름 짓기를 시작한다.
void BeginNaming(const SharedPtr<Request>& request, AssetId skeleton) noexcept {
    const SharedPtr<AssetBrowsingToken> pending = request->services.pending.Lock();
    if (!pending) {
        LogEnded(request->kind.defaultName);
        return;
    }

    auto begun = request->browsing.BeginCreate(
        {.folder = request->folder.View(),
         .name = request->kind.defaultName,
         .type = request->kind.type,
         .create =
             AssetCreator::CreateLambda([request, skeleton](const AssetCreateArgs& args) noexcept {
                 return CreateSkeletonAsset(request->services, args, skeleton, request->kind);
             })});
    if (!begun) {
        Log::Error(LogEditorAnimation, "{Name} could not be named in {Folder} ({Error})",
                   request->kind.defaultName, request->folder.View(), ErrorCodeName(begun.Error()));
        NotifySkeletonAssetCreateFailed(request->services, request->kind.failed, begun.Error(), {});
        return;
    }

    *pending = Move(begun.Value());
}

} // namespace skeleton_asset_create

void NotifySkeletonAssetCreateFailed(const SkeletonAssetCreateServices& services,
                                     TextLiteral failed, ErrorCode error, Text&& reason) noexcept {
    ui::NotificationInfo info(services.allocator);
    info.text = Text(failed);
    info.subText = reason.IsEmpty() ? Text::FromValue(ErrorCodeName(error)) : Move(reason);
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)services.notifications.AddShowLogLink(info);
    // 띄우지 못하면 Add가 까닭을 남긴다.
    (void)services.notifications.Add(Move(info));
}

void BeginSkeletonAssetCreate(const SkeletonAssetCreateServices& services,
                              const AssetCreationStart& start, SkeletonAssetKind&& kind) noexcept {
    using namespace skeleton_asset_create;
    const SharedPtr<AssetBrowsingToken> pending = services.pending.Lock();
    if (!pending) {
        LogEnded(kind.defaultName);
        return;
    }

    const TextLiteral failed = kind.failed;
    auto request = SharedPtr<Request>::TryMake(services.allocator, services, start, Move(kind));
    Result<void> opened = request ? request.Value()->folder.TryAssign(start.folder)
                                  : Result<void>::Failure(request.Error());
    if (opened) {
        const TypeId skeletons[] = {ObjectTypeIdOf<Skeleton>()};
        auto picking = start.browsing.OpenAssetPicker(
            start.owner, {.title = Text(PickSkeletonText),
                          .config = {.types = skeletons,
                                     .selection = AssetPickerSelectionMode::Single,
                                     .view = AssetPickerViewMode::List},
                          .onChosen = AssetPickerCallback::CreateLambda(
                              [asked = request.Value()](Span<const AssetId> chosen) noexcept {
                                  if (!chosen.IsEmpty()) {
                                      BeginNaming(asked, chosen[0]);
                                  }
                              })});
        if (picking) {
            *pending = Move(picking.Value());
        } else {
            opened = Result<void>::Failure(picking.Error());
        }
    }

    if (!opened) {
        Log::Error(LogEditorAnimation, "The skeleton picker could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        NotifySkeletonAssetCreateFailed(services, failed, opened.Error(), {});
    }
}

Result<AssetId> CreateSkeletonAsset(const SkeletonAssetCreateServices& services,
                                    const AssetCreateArgs& args, AssetId skeleton,
                                    const SkeletonAssetKind& kind) noexcept {
    using namespace skeleton_asset_create;
    EditorAssetSession* session = services.extensions.AssetSession();
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogEditorAnimation,
                   "'{Path}' could not be created without an open editor asset session", args.path);
        NotifySkeletonAssetCreateFailed(services, kind.failed, ErrorCode::NotReady, {});
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    const auto opened = OpenAssetObject(session->Packages(), skeleton);
    if (!opened) {
        Log::Error(LogEditorAnimation, "'{Path}' could not open its skeleton {Skeleton} ({Error})",
                   args.path, skeleton, ErrorCodeName(opened.Error()));
        NotifySkeletonAssetCreateFailed(
            services, kind.failed, opened.Error(),
            opened.Error() == ErrorCode::NotFound ? Text(MissingSkeletonText) : Text());
        return Result<AssetId>::Failure(opened.Error());
    }

    AssetOperationReport report(services.allocator);
    const auto created =
        session->CreateAsset(args.path, kind.type,
                             AssetCreateInitializer::CreateLambda(
                                 [&opened, &kind](const AssetCreateInitArgs& init) noexcept {
                                     return kind.fill.Execute(init, opened.Value());
                                 }),
                             report);
    if (created) {
        return Result<AssetId>::Success(report.id);
    }

    Log::Error(LogEditorAnimation, "'{Path}' could not be created ({Error}, {Diagnostic})",
               args.path, ErrorCodeName(created.Error()),
               AssetDiagnosticName(report.diagnostic.code));
    NotifySkeletonAssetCreateFailed(services, kind.failed, created.Error(), {});
    return Result<AssetId>::Failure(created.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
