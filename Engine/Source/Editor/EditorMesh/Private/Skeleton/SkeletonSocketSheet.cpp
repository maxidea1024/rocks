#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonSocketSheet.h"

#include "../EditorMeshLog.h"

#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.generated.h>
#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace skeleton_socket_sheet_file {

namespace {

using AssetsVisitor =
    Delegate<Result<void>(const SkeletalMesh& mesh, const Skeleton* skeleton, ObjectHandle handle)>;

// 메시와 스켈레톤을 빌려 visit을 부른다. 스켈레톤이 없으면 null이다.
Result<void> VisitAssets(EditDocument& document, ObjectHandle mesh,
                         const AssetsVisitor& visit) noexcept {
    ObjectRegistry& registry = document.History().Registry();
    const ObjectAccessContext& access = document.History().Access();
    auto borrowed = registry.Resolve<SkeletalMesh>(access, mesh);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    const auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const ObjectHandle handle = value.Value()->skeleton.Handle();
    if (handle.IsNull()) {
        return visit.Execute(*value.Value(), nullptr, handle);
    }

    auto skeleton = registry.Resolve<Skeleton>(access, handle);
    if (!skeleton) {
        return Result<void>::Failure(skeleton.Error());
    }

    const auto skeletonValue = skeleton.Value().Get();
    return skeletonValue ? visit.Execute(*value.Value(), skeletonValue.Value(), handle)
                         : Result<void>::Failure(skeletonValue.Error());
}

// T의 sockets를 next로 바꾼다. 자리를 먼저 잡아 도중에 비지 않게 한다.
template <class T>
Result<void> StoreSockets(EditDocument& document, const SkeletonSocketSide& side) noexcept {
    TransactionHistory& history = document.History();
    auto borrowed = history.Registry().ResolveForWrite<T>(history.Access(), side.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    const auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    Array<BoneSocket>& sockets = value.Value()->sockets;
    if (auto reserved = sockets.TryReserve(side.sockets.Size()); !reserved) {
        return reserved;
    }

    sockets.Clear();
    return sockets.TryAppend(side.sockets.View());
}

} // namespace

} // namespace skeleton_socket_sheet_file

using namespace skeleton_socket_sheet_file;

Result<void> SkeletonSocketSheet::Read(EditDocument& document, ObjectHandle mesh) noexcept {
    for (SkeletonSocketSide* const side : {&skeleton_, &mesh_}) {
        side->object = {};
        side->sockets.Clear();
        side->changed = false;
    }

    return VisitAssets(document, mesh,
                       AssetsVisitor::CreateLambda([this, mesh](const SkeletalMesh& value,
                                                                const Skeleton* skeleton,
                                                                ObjectHandle handle) noexcept {
                           mesh_.object = mesh;
                           skeleton_.object = handle;
                           if (auto copied = mesh_.sockets.TryAppend(value.sockets.View());
                               !copied || skeleton == nullptr) {
                               return copied;
                           }

                           return skeleton_.sockets.TryAppend(skeleton->sockets.View());
                       }));
}

BoneSocket* SkeletonSocketSheet::Find(const SkeletonItemRef& ref) noexcept {
    if (ref.IsSocket()) {
        for (BoneSocket& socket : Side(ref.kind).sockets) {
            if (socket.name == ref.name) {
                return &socket;
            }
        }
    }

    return nullptr;
}

bool SkeletonSocketSheet::IsNameUsed(Name name) const noexcept {
    for (const SkeletonSocketSide* const side : {&skeleton_, &mesh_}) {
        for (const BoneSocket& socket : side->sockets) {
            if (socket.name == name) {
                return true;
            }
        }
    }

    return false;
}

Result<void> SkeletonSocketSheet::Add(SkeletonItemKind kind, const BoneSocket& socket) noexcept {
    SkeletonSocketSide& side = Side(kind);
    if (side.object.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    side.changed = true;
    return side.sockets.TryPushBack(socket);
}

bool SkeletonSocketSheet::Remove(const SkeletonItemRef& ref) noexcept {
    const BoneSocket* const found = Find(ref);
    if (found == nullptr) {
        return false;
    }

    SkeletonSocketSide& side = Side(ref.kind);
    side.changed = true;
    return side.sockets.TryRemoveAt(static_cast<usize>(found - side.sockets.Data())).IsOk();
}

Result<void> SkeletonSocketSheet::Write(EditDocument& document, EditorPackageSet& packages,
                                        StringView title) noexcept {
    ObjectHandle objects[2];
    usize count = 0;
    for (const SkeletonSocketSide* const side : {&skeleton_, &mesh_}) {
        if (side->changed) {
            objects[count++] = side->object;
        }
    }

    if (count == 0) {
        return Result<void>::Success();
    }

    return EditRecorded(document.History(), packages, title,
                        Span<const ObjectHandle>(objects, count),
                        RecordedWrite::CreateLambda([this, &document]() noexcept {
                            Result<void> stored = Result<void>::Success();
                            if (skeleton_.changed) {
                                stored = StoreSockets<Skeleton>(document, skeleton_);
                            }

                            if (stored && mesh_.changed) {
                                stored = StoreSockets<SkeletalMesh>(document, mesh_);
                            }

                            return stored;
                        }));
}

Optional<Transform3d> FindReferencePlace(const BoneHierarchy& bones,
                                         Span<const VirtualBone> virtualBones, Name name) noexcept {
    // 가상 본의 타깃은 앞에 있는 가상 본일 수 있다. 뒤에서부터 따라가면 한 번에 끝난다.
    for (usize index = virtualBones.Size(); index > 0; --index) {
        if (virtualBones[index - 1].name == name) {
            name = virtualBones[index - 1].targetBone;
        }
    }

    int32 bone = FindBoneIndex(bones, name);
    if (bone == NoParentBone || bones.referencePose.Size() != bones.bones.Size()) {
        return {};
    }

    Transform3d place = bones.referencePose[static_cast<usize>(bone)].ToTransform3d();
    // 부모는 늘 앞에 있다. 어긋난 에셋에서 끝없이 돌지 않게 한다.
    for (int32 parent = bones.bones[static_cast<usize>(bone)].parentIndex;
         parent >= 0 && parent < bone; parent = bones.bones[static_cast<usize>(bone)].parentIndex) {
        place = Transform3d::MultiplyDiscardShear(
            place, bones.referencePose[static_cast<usize>(parent)].ToTransform3d());
        bone = parent;
    }

    return place;
}

Result<void> KeepSocketPlace(EditDocument& document, ObjectHandle mesh, SkeletonItemKind kind,
                             Name parent, BoneSocket& socket) noexcept {
    return VisitAssets(
        document, mesh,
        AssetsVisitor::CreateLambda([kind, parent, &socket](const SkeletalMesh& value,
                                                            const Skeleton* skeleton,
                                                            ObjectHandle) noexcept {
            const bool onSkeleton = kind == SkeletonItemKind::SkeletonSocket;
            if (onSkeleton && skeleton == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            const BoneHierarchy& bones = onSkeleton ? skeleton->bones : value.bones;
            const Span<const VirtualBone> virtualBones =
                skeleton != nullptr ? skeleton->virtualBones.View() : Span<const VirtualBone>();
            const auto from = FindReferencePlace(bones, virtualBones, socket.boneName);
            const auto to = FindReferencePlace(bones, virtualBones, parent);
            if (!from.HasValue() || !to.HasValue()) {
                Log::Warning(LogEditorMesh, "A socket could not keep its place because its old or "
                                            "new parent has no reference pose");
                return Result<void>::Success();
            }

            const Transform local(socket.relativeRotation.ToQuaternion(), socket.relativeLocation,
                                  socket.relativeScale);
            const Transform kept =
                Transform3d::MultiplyDiscardShear(local.ToTransform3d(), from.Value())
                    .RelativeToDiscardShear(to.Value())
                    .ToTransform();
            const auto rotation = Rotator<double>::TryFromQuaternion(kept.rotation);
            if (!rotation) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            socket.relativeLocation = kept.translation;
            socket.relativeRotation = rotation.Value();
            socket.relativeScale = kept.scale;
            return Result<void>::Success();
        }));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
