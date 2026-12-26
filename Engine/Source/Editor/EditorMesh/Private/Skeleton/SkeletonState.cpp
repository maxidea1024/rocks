#include "SkeletonState.h"

#include "../EditorMeshLog.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/RegistryEditing.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace skeleton_state_file {

namespace {

bool IsSameNames(Span<const Name> left, Span<const Name> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

} // namespace

} // namespace skeleton_state_file

using namespace skeleton_state_file;

SkeletonState::SkeletonState(Allocator& allocator) noexcept
    : allocator_(allocator), model_(allocator), selection_(allocator), requiredBones_(allocator),
      weightedBones_(allocator), modelChanged_(allocator), assetsRead_(allocator),
      previewChanged_(allocator) {
}

SkeletonState::~SkeletonState() noexcept {
    Release();
}

Result<void> SkeletonState::Start(const StartArgs& args) noexcept {
    if (args.document == nullptr || args.mesh.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (document_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto watching = watch_.Start(args.document->Editing(),
                                     Delegate<void()>::CreateRaw(this, &SkeletonState::Refresh));
        !watching) {
        return watching;
    }

    if (auto listening = args.document->AddListener(*this); !listening) {
        watch_.Stop();
        return listening;
    }

    document_ = args.document;
    mesh_ = args.mesh;
    ReadInto(model_);
    return Result<void>::Success();
}

void SkeletonState::Release() noexcept {
    if (document_ == nullptr) {
        return;
    }

    watch_.Stop();
    document_->RemoveListener(*this);
    document_ = nullptr;
    mesh_ = {};
}

Result<void> SkeletonState::SetLodBones(Span<const Name> required,
                                        Span<const Name> weighted) noexcept {
    // 화면은 LOD의 본이 그대로여도 알린다. 그때 다시 알리면 고치던 이름을 버리게 된다.
    if (hasLodBones_ && IsSameNames(requiredBones_.View(), required) &&
        IsSameNames(weightedBones_.View(), weighted)) {
        return Result<void>::Success();
    }

    Array<Name> nextRequired(allocator_);
    Array<Name> nextWeighted(allocator_);
    if (auto copied = nextRequired.TryAppend(required); !copied) {
        return copied;
    }

    if (auto copied = nextWeighted.TryAppend(weighted); !copied) {
        return copied;
    }

    requiredBones_ = Move(nextRequired);
    weightedBones_ = Move(nextWeighted);
    hasLodBones_ = true;
    model_.SetLodBones(required, weighted);
    ++itemsRevision_;
    modelChanged_.Broadcast();
    return Result<void>::Success();
}

void SkeletonState::SetSocketFilter(SkeletonSocketFilter filter) noexcept {
    if (filter != socketFilter_) {
        socketFilter_ = filter;
        ++itemsRevision_;
        modelChanged_.Broadcast();
    }
}

bool SkeletonState::PreviewSocket(const SkeletonSocketPreview& preview) noexcept {
    const uint32 item = preview.socket.IsSocket() ? model_.Find(preview.socket) : NoSkeletonItem;
    if (item == NoSkeletonItem) {
        return false;
    }

    (void)DropPreview();
    previewStart_ = model_.Items()[item].place;
    preview_ = preview;
    model_.SetPlace(item, SocketPlaceOf(preview.value));
    previewChanged_.Broadcast();
    return true;
}

void SkeletonState::EndPreview() noexcept {
    if (DropPreview()) {
        previewChanged_.Broadcast();
    }
}

bool SkeletonState::DropPreview() noexcept {
    if (!preview_.HasValue()) {
        return false;
    }

    if (const uint32 item = model_.Find(preview_.Value().socket); item != NoSkeletonItem) {
        model_.SetPlace(item, previewStart_);
    }

    preview_ = {};
    return true;
}

void SkeletonState::OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept {
    (void)document;
    (void)revision;
    Refresh();
}

void SkeletonState::Refresh() noexcept {
    SkeletonModel next(allocator_);
    ReadInto(next);
    const bool previewed = DropPreview();
    const bool changed = !next.IsSame(model_);
    if (changed) {
        if (!next.HasSameItems(model_)) {
            ++itemsRevision_;
        }

        model_ = Move(next);
        selection_.KeepIn(model_);
    }

    assetsRead_.Broadcast();
    if (changed) {
        modelChanged_.Broadcast();
    } else if (previewed) {
        previewChanged_.Broadcast();
    }
}

void SkeletonState::ReadInto(SkeletonModel& out) noexcept {
    const auto read = Read(out);
    if (!read && !readFailed_) {
        Log::Warning(LogEditorMesh, "The bones and sockets of the mesh could not be read: {Error}",
                     ErrorCodeName(read.Error()));
    }

    readFailed_ = !read;
    if (!read) {
        out = SkeletonModel(allocator_);
        return;
    }

    if (hasLodBones_) {
        const Array<Name>& required = requiredBones_;
        const Array<Name>& weighted = weightedBones_;
        out.SetLodBones(required.View(), weighted.View());
    }
}

Result<void> SkeletonState::Read(SkeletonModel& out) noexcept {
    ObjectRegistry& registry = document_->History().Registry();
    const ObjectAccessContext& access = document_->History().Access();
    auto mesh = registry.Resolve<SkeletalMesh>(access, mesh_);
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    const auto meshValue = mesh.Value().Get();
    if (!meshValue) {
        return Result<void>::Failure(meshValue.Error());
    }

    const ObjectHandle handle = meshValue.Value()->skeleton.Handle();
    watch_.SetTarget(handle);
    SkeletonModel::Input input{.meshBones = &meshValue.Value()->bones,
                               .meshSockets = meshValue.Value()->sockets.View(),
                               .names = registry.Names()};
    if (handle.IsNull()) {
        return out.Build(input);
    }

    auto skeleton = registry.Resolve<Skeleton>(access, handle);
    if (!skeleton) {
        return Result<void>::Failure(skeleton.Error());
    }

    const auto skeletonValue = skeleton.Value().Get();
    if (!skeletonValue) {
        return Result<void>::Failure(skeletonValue.Error());
    }

    input.skeleton = skeletonValue.Value();
    return out.Build(input);
}

} // namespace rocks::editor
