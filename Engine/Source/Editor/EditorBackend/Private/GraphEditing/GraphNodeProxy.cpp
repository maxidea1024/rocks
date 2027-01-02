#include "GraphNodeProxy.h"

#include "GraphNodeDocument.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/EditorBackendLog.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor::detail {

namespace {

// 대리 Registry의 문맥 ID다(다른 Registry와 겹치지 않는 고정 값 — "GRNDPRXY").
constexpr ContextId GraphNodeProxyContext{0x47524e4450525859, 1};

} // namespace

Result<void> GraphNodeProxy::Open(Allocator& allocator, ObjectRegistry& assets,
                                  const EditDocuments& owners, DocumentId owner) const noexcept {
    if (assets.Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RegistryOptions options;
    options.names = assets.Names();
    auto madeObjects = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, assets.Types(),
                                                          GraphNodeProxyContext, options);
    if (!madeObjects) {
        return Result<void>::Failure(madeObjects.Error());
    }

    objects = Move(madeObjects.Value());
    auto madeDocument =
        UniquePtr<GraphNodeDocument>::TryMake(allocator, allocator, *objects, owners, owner);
    if (!madeDocument) {
        return Result<void>::Failure(madeDocument.Error());
    }

    document = Move(madeDocument.Value());
    if (auto started = document->Start(); !started) {
        return started;
    }

    auto madeDocuments = UniquePtr<EditDocuments>::TryMake(allocator, allocator);
    if (!madeDocuments) {
        return Result<void>::Failure(madeDocuments.Error());
    }

    documents = Move(madeDocuments.Value());
    if (auto registered = documents->Register(*document); !registered) {
        return Result<void>::Failure(registered.Error());
    }

    auto madeCommands = UniquePtr<EditCommands>::TryMake(allocator, allocator, *documents);
    if (!madeCommands) {
        return Result<void>::Failure(madeCommands.Error());
    }

    commands = Move(madeCommands.Value());
    return Result<void>::Success();
}

void GraphNodeProxy::Close() const noexcept {
    // 명령(열린 끌기를 되돌린다) → 문서 등록 해제 → 문서(대리 root를 놓는다) → Registry 순이다.
    commands = nullptr;
    if (documents != nullptr && document != nullptr) {
        documents->Unregister(*document);
    }

    documents = nullptr;
    document = nullptr;
    if (objects != nullptr) {
        if (auto shut = objects->Shutdown(objects->OwnerAccess()); !shut) {
            Log::Error(LogEditorBackend, "The graph node registry did not shut down ({Error})",
                       ErrorCodeName(shut.Error()));
        }

        objects = nullptr;
    }
}

} // namespace rocks::editor::detail
