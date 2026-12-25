#include <AnimationTools/CurveInfoImport.h>

#include <Core/Move.h>

namespace rocks {

Result<void> InternCurveInfos(NamePool& names, Span<const SkeletonImportCurve> source,
                              Array<SkeletonCurveInfo>& out, usize& failed) noexcept {
    failed = CurveInfoNoIndex;
    if (auto reserved = out.TryReserve(out.Size() + source.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < source.Size(); ++index) {
        const SkeletonImportCurve& item = source[index];
        const auto name = names.TryIntern(item.name);
        if (!name) {
            failed = index;
            return Result<void>::Failure(name.Error());
        }

        SkeletonCurveInfo curve(out.GetAllocator());
        curve.name = name.Value();
        curve.isMaterial = item.isMaterial;
        curve.isMorphTarget = item.isMorphTarget;
        curve.maxLod = item.maxLod;
        if (auto reserved = curve.linkedBones.TryReserve(item.linkedBones.Size()); !reserved) {
            return reserved;
        }

        for (const StringView linked : item.linkedBones) {
            const auto bone = names.TryIntern(linked);
            if (!bone) {
                failed = index;
                return Result<void>::Failure(bone.Error());
            }

            (void)curve.linkedBones.TryPushBack(bone.Value());
        }

        (void)out.TryPushBack(Move(curve));
    }

    return Result<void>::Success();
}

void MergeCurveInfo(SkeletonCurveInfo& kept, const SkeletonCurveInfo& other) noexcept {
    kept.isMaterial = kept.isMaterial || other.isMaterial;
    kept.isMorphTarget = kept.isMorphTarget || other.isMorphTarget;
}

Result<void> MergeCurveInfos(Array<SkeletonCurveInfo>& existing,
                             Array<SkeletonCurveInfo>& added) noexcept {
    const usize before = existing.Size();
    for (SkeletonCurveInfo& item : added) {
        SkeletonCurveInfo* match = nullptr;
        for (usize index = 0; index < before && match == nullptr; ++index) {
            if (existing[index].name == item.name) {
                match = &existing[index];
            }
        }

        if (match != nullptr) {
            MergeCurveInfo(*match, item);
            continue;
        }

        if (auto pushed = existing.TryPushBack(Move(item)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
