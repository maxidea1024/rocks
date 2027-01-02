// 내보낼 나무의 본을 스켈레톤에 쓴다(Docs/Design/Foliage 19.4절).
#include "PlantSkeletonWriter.h"

#include "PlantGraphExportLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks::plant {

namespace {

bool HasBone(const Skeleton& skeleton, Name name) noexcept {
    if (FindBoneIndex(skeleton.bones, name) >= 0) {
        return true;
    }

    for (const VirtualBone& bone : skeleton.virtualBones) {
        if (bone.name == name) {
            return true;
        }
    }

    return false;
}

// keep이 거짓인 것을 뺀다. 차례는 그대로다. 뺀 수를 removed에 더한다.
template <class T, class Keep>
Result<void> KeepOnly(Array<T>& items, usize& removed, Keep&& keep) noexcept {
    for (usize index = 0; index < items.Size();) {
        if (keep(items[index])) {
            ++index;
            continue;
        }

        if (auto erased = items.TryRemoveAt(index); !erased) {
            return erased;
        }

        ++removed;
    }

    return Result<void>::Success();
}

class SkeletonWriter {
public:
    SkeletonWriter(Span<const PlantExportBone> bones, NamePool& names, Skeleton& skeleton) noexcept
        : bones_(bones), names_(names), skeleton_(skeleton),
          allocator_(skeleton.sockets.GetAllocator()), hierarchy_(allocator_), modes_(allocator_),
          oldIndices_(allocator_) {
    }

    Result<void> Run(StringView path) noexcept {
        if (auto made = MakeBones(); !made) {
            return made;
        }

        // 옛 본의 번호를 아는 동안 리타깃 원본의 자세를 옮긴다.
        for (NamedReferencePose& source : skeleton_.retargetSources) {
            if (auto moved = MovePose(source.pose); !moved) {
                return moved;
            }
        }

        skeleton_.bones = Move(hierarchy_);
        skeleton_.retargetModes = Move(modes_);
        return DropLostBones(path);
    }

private:
    Result<void> MakeBones() noexcept {
        for (const PlantExportBone& bone : bones_) {
            auto name = names_.TryIntern(bone.name.View());
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            BoneInfo info(allocator_);
            info.name = name.Value();
            info.parentIndex = bone.parent == PlantExportBone::None
                                   ? NoParentBone
                                   : static_cast<int32>(bone.parent);
            const int32 old = FindBoneIndex(skeleton_.bones, name.Value());
            const bool hasMode =
                old >= 0 && static_cast<usize>(old) < skeleton_.retargetModes.Size();
            auto added = hierarchy_.bones.TryPushBack(Move(info));
            if (added) {
                added = hierarchy_.referencePose.TryPushBack(bone.pose);
            }

            if (added) {
                added = modes_.TryPushBack(hasMode ? skeleton_.retargetModes[old]
                                                   : BoneTranslationRetarget::Animation);
            }

            if (added) {
                added = oldIndices_.TryPushBack(old);
            }

            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> MovePose(Array<Transform>& pose) noexcept {
        Array<Transform> moved(allocator_);
        for (usize bone = 0; bone < oldIndices_.Size(); ++bone) {
            const int32 old = oldIndices_[bone];
            const bool isKept = old >= 0 && static_cast<usize>(old) < pose.Size();
            if (auto added = moved.TryPushBack(isKept ? pose[old] : hierarchy_.referencePose[bone]);
                !added) {
                return added;
            }
        }

        pose = Move(moved);
        return Result<void>::Success();
    }

    Result<void> DropLostBones(StringView path) noexcept {
        // 가상 본은 앞의 가상 본을 가리킬 수 있다. 하나를 빼면 뒤의 것도 빠지므로 앞에서부터 본다.
        usize virtualBones = 0;
        auto step = KeepOnly(
            skeleton_.virtualBones, virtualBones, [this](const VirtualBone& bone) noexcept {
                return HasBone(skeleton_, bone.sourceBone) && HasBone(skeleton_, bone.targetBone);
            });
        const auto isKept = [this](Name bone) noexcept { return HasBone(skeleton_, bone); };
        usize sockets = 0;
        if (step) {
            step = KeepOnly(skeleton_.sockets, sockets, [&](const BoneSocket& socket) noexcept {
                return isKept(socket.boneName);
            });
        }

        usize links = 0;
        for (SkeletonCurveInfo& curve : skeleton_.curves) {
            if (step) {
                step = KeepOnly(curve.linkedBones, links, isKept);
            }
        }

        usize scales = 0;
        for (BoneBlendProfile& profile : skeleton_.blendProfiles) {
            if (step) {
                step = KeepOnly(profile.bones, scales, [&](const BoneBlendScale& scale) noexcept {
                    return isKept(scale.boneName);
                });
            }
        }

        if (step && virtualBones + sockets + links + scales > 0) {
            Log::Warning(LogPlantExport,
                         "{Path}: the plant no longer has some bones, so {VirtualBones} virtual "
                         "bones, {Sockets} sockets, {Links} curve links and {Scales} blend profile "
                         "entries were removed",
                         path, virtualBones, sockets, links, scales);
        }

        return step;
    }

    Span<const PlantExportBone> bones_;
    NamePool& names_;
    Skeleton& skeleton_;
    Allocator& allocator_;
    BoneHierarchy hierarchy_;
    Array<BoneTranslationRetarget> modes_;
    // 새 본마다 옛 스켈레톤의 번호다. 없었으면 음수다.
    Array<int32> oldIndices_;
};

} // namespace

Result<void> WritePlantSkeleton(Span<const PlantExportBone> bones, StringView path, NamePool& names,
                                Skeleton& skeleton) noexcept {
    if (auto written = SkeletonWriter(bones, names, skeleton).Run(path); !written) {
        return written;
    }

    SkeletonDiagnostic failure;
    auto valid = ValidateSkeleton(skeleton, names, skeleton.sockets.GetAllocator(), &failure);
    if (!valid) {
        Log::Error(LogPlantExport, "{Path}: the skeleton is not valid: {Issue} at {Index}", path,
                   SkeletonIssueName(failure.issue), failure.index);
    }

    return valid;
}

} // namespace rocks::plant
