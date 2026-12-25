#include "CurveInfoAccess.h"

#include <Animation/Skeleton.generated.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace curve_info_access_file {

namespace {

template <class T>
Result<void> ReadFrom(TransactionHistory& history, ObjectHandle owner,
                      const CurveInfoReader& read) noexcept {
    auto borrowed = history.Registry().Resolve<T>(history.Access(), owner);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    const auto value = borrowed.Value().Get();
    return value ? read.Execute(value.Value()->curves) : Result<void>::Failure(value.Error());
}

template <class T>
Result<void> WriteTo(TransactionHistory& history, ObjectHandle owner,
                     const CurveInfoWriter& write) noexcept {
    auto borrowed = history.Registry().ResolveForWrite<T>(history.Access(), owner);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    const auto value = borrowed.Value().Get();
    return value ? write.Execute(value.Value()->curves) : Result<void>::Failure(value.Error());
}

bool IsMesh(TransactionHistory& history, ObjectHandle owner) noexcept {
    return history.Registry().Resolve<SkeletalMesh>(history.Access(), owner).IsOk();
}

} // namespace

} // namespace curve_info_access_file

using namespace curve_info_access_file;

Result<void> ReadCurveInfos(TransactionHistory& history, ObjectHandle owner,
                            const CurveInfoReader& read) noexcept {
    return IsMesh(history, owner) ? ReadFrom<SkeletalMesh>(history, owner, read)
                                  : ReadFrom<Skeleton>(history, owner, read);
}

Result<void> WriteCurveInfos(TransactionHistory& history, ObjectHandle owner,
                             const CurveInfoWriter& write) noexcept {
    return IsMesh(history, owner) ? WriteTo<SkeletalMesh>(history, owner, write)
                                  : WriteTo<Skeleton>(history, owner, write);
}

Result<void> CopyCurveInfo(const SkeletonCurveInfo& from, SkeletonCurveInfo& to) noexcept {
    Array<Name> bones(to.linkedBones.GetAllocator());
    if (auto copied = bones.TryAppend(from.linkedBones.View()); !copied) {
        return copied;
    }

    to.name = from.name;
    to.isMaterial = from.isMaterial;
    to.isMorphTarget = from.isMorphTarget;
    to.linkedBones = Move(bones);
    to.maxLod = from.maxLod;
    return Result<void>::Success();
}

bool IsSameShownName(Name left, Name right) noexcept {
    return left == right && left.displayId == right.displayId;
}

bool IsSameCurveValues(const SkeletonCurveInfo& left, const SkeletonCurveInfo& right) noexcept {
    bool same = left.isMaterial == right.isMaterial && left.isMorphTarget == right.isMorphTarget &&
                left.maxLod == right.maxLod && left.linkedBones.Size() == right.linkedBones.Size();
    for (usize index = 0; same && index < left.linkedBones.Size(); ++index) {
        same = IsSameShownName(left.linkedBones[index], right.linkedBones[index]);
    }

    return same;
}

bool IsSameCurveInfo(const SkeletonCurveInfo& left, const SkeletonCurveInfo& right) noexcept {
    return IsSameShownName(left.name, right.name) && IsSameCurveValues(left, right);
}

} // namespace rocks::editor
