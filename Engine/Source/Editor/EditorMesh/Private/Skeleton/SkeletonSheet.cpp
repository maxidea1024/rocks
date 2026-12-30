#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonSheet.h"

#include "../EditorMeshLog.h"
#include "SkeletonVirtualBones.h"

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

namespace skeleton_sheet_file {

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

// to를 from으로 바꾼다. 자리를 먼저 잡아 도중에 비지 않게 한다.
template <class T>
Result<void> Store(Array<T>& to, const Array<T>& from) noexcept {
    if (auto reserved = to.TryReserve(from.Size()); !reserved) {
        return reserved;
    }

    to.Clear();
    return to.TryAppend(from.View());
}

// 쓰려고 빌린 object를 store(값)에 준다.
template <class T, class Fn>
Result<void> StoreInto(EditDocument& document, ObjectHandle object, Fn&& store) noexcept {
    TransactionHistory& history = document.History();
    auto borrowed = history.Registry().ResolveForWrite<T>(history.Access(), object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    const auto value = borrowed.Value().Get();
    return value ? store(*value.Value()) : Result<void>::Failure(value.Error());
}

} // namespace

} // namespace skeleton_sheet_file

using namespace skeleton_sheet_file;

Result<void> SkeletonSheet::Read(EditDocument& document, ObjectHandle mesh) noexcept {
    for (SkeletonSocketSide* const side : {&skeleton_, &mesh_}) {
        side->object = {};
        side->sockets.Clear();
        side->changed = false;
    }

    virtualBones_.Clear();
    virtualBonesChanged_ = false;
    retargeting_.Clear();
    blendProfiles_.Clear();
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

                           auto copied = skeleton_.sockets.TryAppend(skeleton->sockets.View());
                           if (copied) {
                               copied = virtualBones_.TryAppend(skeleton->virtualBones.View());
                           }

                           if (copied) {
                               copied = retargeting_.Read(*skeleton);
                           }

                           return copied ? blendProfiles_.Read(*skeleton) : Move(copied);
                       }));
}

BoneSocket* SkeletonSheet::Find(const SkeletonItemRef& ref) noexcept {
    if (ref.IsSocket()) {
        for (BoneSocket& socket : Side(ref.kind).sockets) {
            if (socket.name == ref.name) {
                return &socket;
            }
        }
    }

    return nullptr;
}

bool SkeletonSheet::IsNameUsed(Name name) const noexcept {
    for (const SkeletonSocketSide* const side : {&skeleton_, &mesh_}) {
        for (const BoneSocket& socket : side->sockets) {
            if (socket.name == name) {
                return true;
            }
        }
    }

    return false;
}

Result<void> SkeletonSheet::Add(SkeletonItemKind kind, const BoneSocket& socket) noexcept {
    SkeletonSocketSide& side = Side(kind);
    if (side.object.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    side.changed = true;
    return side.sockets.TryPushBack(socket);
}

bool SkeletonSheet::Remove(const SkeletonItemRef& ref) noexcept {
    const BoneSocket* const found = Find(ref);
    if (found == nullptr) {
        return false;
    }

    SkeletonSocketSide& side = Side(ref.kind);
    side.changed = true;
    return side.sockets.TryRemoveAt(static_cast<usize>(found - side.sockets.Data())).IsOk();
}

Result<void> SkeletonSheet::AddVirtualBone(const VirtualBone& bone) noexcept {
    if (skeleton_.object.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    virtualBonesChanged_ = true;
    return virtualBones_.TryPushBack(bone);
}

void SkeletonSheet::RenameVirtualBone(Name from, Name to) noexcept {
    editor::RenameVirtualBone(virtualBones_.View(), from, to);
    virtualBonesChanged_ = true;
    MoveSockets(from, to);
}

bool SkeletonSheet::RemoveVirtualBone(Name name) noexcept {
    const Optional<VirtualBone> removed = editor::RemoveVirtualBone(virtualBones_, name);
    if (!removed.HasValue()) {
        return false;
    }

    virtualBonesChanged_ = true;
    MoveSockets(name, removed.Value().targetBone);
    return true;
}

void SkeletonSheet::MoveSockets(Name from, Name to) noexcept {
    for (SkeletonSocketSide* const side : {&skeleton_, &mesh_}) {
        for (BoneSocket& socket : side->sockets) {
            if (socket.boneName == from) {
                socket.boneName = to;
                side->changed = true;
            }
        }
    }
}

Result<void> SkeletonSheet::StoreSkeleton(Skeleton& value) noexcept {
    if (skeleton_.changed) {
        if (auto stored = Store(value.sockets, skeleton_.sockets); !stored) {
            return stored;
        }
    }

    if (virtualBonesChanged_) {
        if (auto stored = Store(value.virtualBones, virtualBones_); !stored) {
            return stored;
        }
    }

    if (retargeting_.IsChanged()) {
        if (auto stored = Store(value.retargetModes, retargeting_.Modes()); !stored) {
            return stored;
        }
    }

    return blendProfiles_.IsChanged() ? CopyBlendProfiles(blendProfiles_.All(), value.blendProfiles)
                                      : Result<void>::Success();
}

Result<void> SkeletonSheet::StoreAssets(EditDocument& document) noexcept {
    if (IsChanged(SkeletonItemKind::SkeletonSocket)) {
        auto stored =
            StoreInto<Skeleton>(document, skeleton_.object,
                                [this](Skeleton& value) noexcept { return StoreSkeleton(value); });
        if (!stored) {
            return stored;
        }
    }

    return mesh_.changed ? StoreInto<SkeletalMesh>(document, mesh_.object,
                                                   [this](SkeletalMesh& value) noexcept {
                                                       return Store(value.sockets, mesh_.sockets);
                                                   })
                         : Result<void>::Success();
}

Result<void> SkeletonSheet::Write(EditDocument& document, EditorPackageSet& packages,
                                  StringView title) noexcept {
    ObjectHandle objects[2];
    usize count = 0;
    if (IsChanged(SkeletonItemKind::SkeletonSocket)) {
        objects[count++] = skeleton_.object;
    }

    if (IsChanged(SkeletonItemKind::MeshSocket)) {
        objects[count++] = mesh_.object;
    }

    if (count == 0) {
        return Result<void>::Success();
    }

    return EditRecorded(document.History(), packages, title,
                        Span<const ObjectHandle>(objects, count),
                        RecordedWrite::CreateLambda(
                            [this, &document]() noexcept { return StoreAssets(document); }));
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
