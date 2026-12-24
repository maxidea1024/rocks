#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshEditTarget.h"

#include "EditorMeshLog.h"

#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Mesh/Common/MeshMaterialSlot.generated.h>
#include <Mesh/Common/MeshMaterialSlot.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshSource/MeshSource.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>

namespace rocks::editor {

namespace {

// mesh를 T로 빌려 fill(값)로 view를 채우고 visit을 부른다.
template <class T, class Fill>
Result<bool> VisitAs(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle mesh,
                     bool write, const MeshVisitor& visit, const Fill& fill) noexcept {
    auto borrowed =
        write ? registry.ResolveForWrite<T>(access, mesh) : registry.Resolve<T>(access, mesh);
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<bool>::Failure(pointer.Error());
    }

    MeshView view;
    fill(view, *pointer.Value());
    view.slots = &pointer.Value()->materialSlots;
    return visit.Execute(view);
}

} // namespace

void MeshEditTarget::Set(MeshEditorKind kind, EditDocument& document, EditCommands& commands,
                         ObjectHandle mesh) noexcept {
    kind_ = kind;
    document_ = &document;
    commands_ = &commands;
    mesh_ = mesh;
}

void MeshEditTarget::Reset() noexcept {
    document_ = nullptr;
    commands_ = nullptr;
}

bool MeshEditTarget::CanEdit() const noexcept {
    return IsSet() && !document_->IsReadOnly();
}

Result<bool> MeshEditTarget::Visit(bool write, const MeshVisitor& visit) const noexcept {
    if (!IsSet()) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    ObjectRegistry& registry = document_->History().Registry();
    const ObjectAccessContext& access = document_->History().Access();
    if (kind_ == MeshEditorKind::Skeletal) {
        return VisitAs<SkeletalMesh>(
            registry, access, mesh_, write, visit,
            [](MeshView& view, SkeletalMesh& mesh) noexcept { view.skeletalMesh = &mesh; });
    }

    return VisitAs<StaticMesh>(
        registry, access, mesh_, write, visit,
        [](MeshView& view, StaticMesh& mesh) noexcept { view.staticMesh = &mesh; });
}

Result<void> MeshEditTarget::Edit(Span<const StringView> fields, StringView title,
                                  const MeshVisitor& apply) noexcept {
    const auto fail = [title](ErrorCode error) noexcept {
        Log::Warning(LogEditorMesh, "The mesh edit \"{Title}\" did not apply: {Error}", title,
                     ErrorCodeName(error));
        return Result<void>::Failure(error);
    };
    if (!IsSet()) {
        return fail(ErrorCode::NotReady);
    }

    if (fields.Size() > MaxFields) {
        return fail(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = document_->History().Registry();
    const ObjectAccessContext& access = document_->History().Access();
    Guid ids[MaxFields] = {};
    for (usize index = 0; index < fields.Size(); ++index) {
        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(registry, access, mesh_, fields[index], path);
            !parsed) {
            return fail(parsed.Error());
        }

        ids[index] = path.View().steps[0].fieldId;
    }

    CommandHeader header;
    header.requestId = ++requests_;
    header.document = document_->Id();
    const auto body = Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
        [this, &apply](ObjectHandle, uint32) noexcept { return Visit(true, apply); });
    const CommandResult result =
        commands_->EditFields(header, Span<const ObjectHandle>(&mesh_, 1),
                              Span<const Guid>(ids, fields.Size()), body, title);
    if (result.IsSuccess()) {
        return Result<void>::Success();
    }

    Log::Warning(LogEditorMesh, "The mesh edit \"{Title}\" did not apply: {Status} ({Error})",
                 title, CommandStatusName(result.status), ErrorCodeName(result.error));
    // 까닭 코드가 없는 거절(읽기 전용 등)도 실패다.
    return Result<void>::Failure(result.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                 : result.error);
}

Result<void> MeshEditTarget::LoadSource(const MeshSourceData& data,
                                        MeshSource& out) const noexcept {
    if (!IsSet()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ObjectRegistry& registry = document_->History().Registry();
    const AssetDocument* asset = document_->AsAssetDocument();
    NamePool* pool = registry.Names();
    if (asset == nullptr || pool == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto package = registry.Resolve<Package>(document_->History().Access(), asset->Package());
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto pointer = package.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return out.Load(data, *pointer.Value(), *pool);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
