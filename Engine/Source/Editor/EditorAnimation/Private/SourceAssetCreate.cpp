#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SourceAssetCreate.h"

#include "EditorAnimationLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetBrowsingToken.h>
#include <EditorFramework/Shell/AssetInlineCreateArgs.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>

namespace rocks::editor {

namespace source_asset_create {

// 이름을 짓는 동안 기억하는 것이다.
struct Naming {
    SkeletonAssetCreateServices services;
    SourceAssetKind kind;
    AssetId source;
};

// Asset Browser에서 source로 만들 에셋의 이름을 짓게 한다.
Result<void> BeginNaming(const SkeletonAssetCreateServices& services, ShellAssetBrowsing& browsing,
                         const SourceAssetKind& kind, AssetId source, StringView folder,
                         StringView name, AssetBrowsingToken& pending) noexcept {
    auto asked = SharedPtr<Naming>::TryMake(services.allocator, Naming{services, kind, source});
    if (!asked) {
        return Result<void>::Failure(asked.Error());
    }

    auto begun =
        browsing.BeginCreate({.folder = folder,
                              .name = name,
                              .type = kind.type,
                              .create = AssetCreator::CreateLambda(
                                  [kept = asked.Value()](const AssetCreateArgs& args) noexcept {
                                      return kept->kind.create(kept->services, args, kept->source);
                                  })});
    if (!begun) {
        return Result<void>::Failure(begun.Error());
    }

    pending = Move(begun.Value());
    return Result<void>::Success();
}

} // namespace source_asset_create

void CreateAssetsFromSources(const SkeletonAssetCreateServices& services,
                             const SourceAssetKind& kind, Span<const AssetId> sources,
                             ShellAssetBrowsing* browsing) noexcept {
    const SharedPtr<AssetBrowsingToken> pending = services.pending.Lock();
    if (!pending) {
        // 등록이 끝난 뒤에 남은 메뉴가 불렀다.
        Log::Warning(LogEditorAnimation,
                     "Assets are not created from the selected assets because their editor has "
                     "ended");
        return;
    }

    EditorAssetSession* const session = FindOpenAssetSession(services);
    if (session == nullptr) {
        Log::Error(LogEditorAnimation,
                   "Assets could not be created from the selected assets without an open editor "
                   "asset session");
        NotifySkeletonAssetCreateFailed(services, kind.failed, ErrorCode::NotReady, {});
        return;
    }

    Array<AssetId> made(services.allocator);
    String folder(services.allocator);
    String name(services.allocator);
    for (const AssetId source : sources) {
        auto done = SuggestSiblingAssetPath(*session, source, kind.name, folder, name);
        if (done && sources.Size() == 1 && browsing != nullptr) {
            done = source_asset_create::BeginNaming(services, *browsing, kind, source,
                                                    folder.View(), name.View(), *pending);
        } else if (done) {
            done = folder.TryAppend("/");
            if (done) {
                done = folder.TryAppend(name.View());
            }

            // 만들기의 실패는 만드는 쪽이 알린다.
            const auto created =
                done ? kind.create(services, {.path = folder.View(), .type = kind.type}, source)
                     : Result<AssetId>::Failure(done.Error());
            if (created) {
                (void)made.TryPushBack(created.Value());
            }
        }

        if (!done) {
            Log::Error(LogEditorAnimation,
                       "A new asset from the asset {Asset} could not be named ({Error})", source,
                       ErrorCodeName(done.Error()));
            NotifySkeletonAssetCreateFailed(services, kind.failed, done.Error(), {});
        }
    }

    if (!made.IsEmpty() && browsing != nullptr) {
        (void)browsing->ShowAssets(made.View());
    }
}

EditorAssetSession* FindOpenAssetSession(const SkeletonAssetCreateServices& services) noexcept {
    EditorAssetSession* const session = services.extensions.AssetSession();
    return session != nullptr && session->IsOpen() ? session : nullptr;
}

Result<AssetId> CreateAnimationAsset(const SkeletonAssetCreateServices& services,
                                     const AssetCreateArgs& args, TypeId type, TextLiteral failed,
                                     AssetCreateInitializer&& fill) noexcept {
    EditorAssetSession* const session = FindOpenAssetSession(services);
    if (session == nullptr) {
        Log::Error(LogEditorAnimation,
                   "'{Path}' could not be created without an open editor asset session", args.path);
        NotifySkeletonAssetCreateFailed(services, failed, ErrorCode::NotReady, {});
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    AssetOperationReport report(services.allocator);
    const auto created = session->CreateAsset(args.path, type, Move(fill), report);
    if (created) {
        return Result<AssetId>::Success(report.id);
    }

    Log::Error(LogEditorAnimation, "'{Path}' could not be created ({Error}, {Diagnostic})",
               args.path, ErrorCodeName(created.Error()),
               AssetDiagnosticName(report.diagnostic.code));
    NotifySkeletonAssetCreateFailed(services, failed, created.Error(), {});
    return Result<AssetId>::Failure(created.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
