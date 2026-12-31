#include <Animation/SkeletonMerge.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

namespace rocks {

namespace {

Result<void> FailSkeleton(SkeletonDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                          SkeletonIssue issue, BoneHierarchyRole role, uint32 index) noexcept {
    if (failure != nullptr) {
        *failure = SkeletonDiagnostic{};
        failure->code = code;
        failure->error = error;
        failure->issue = issue;
        failure->role = role;
        failure->index = index;
    }

    return Result<void>::Failure(error);
}

Result<void> AddWarning(PoseSkeletonReport& report, PoseSkeletonWarningKind kind, uint32 index,
                        uint32 related) noexcept {
    PoseSkeletonWarning warning;
    warning.kind = kind;
    warning.index = index;
    warning.related = related;
    return report.warnings.TryPushBack(warning);
}

Transform3f SocketLocal(const BoneSocket& socket) noexcept {
    return Transform(socket.relativeRotation.ToQuaternion(), socket.relativeLocation,
                     socket.relativeScale)
        .RoundToTransform3f();
}

bool IsSocketOnMesh(Span<const BoneSocket> meshSockets, Name name) noexcept {
    for (const BoneSocket& socket : meshSockets) {
        if (socket.name == name) {
            return true;
        }
    }

    return false;
}

} // namespace

const char* PoseSkeletonWarningName(PoseSkeletonWarningKind kind) noexcept {
    switch (kind) {
    case PoseSkeletonWarningKind::VirtualBoneMissingBone:
        return "VirtualBoneMissingBone";
    case PoseSkeletonWarningKind::SocketMissingBone:
        return "SocketMissingBone";
    }

    return "Unknown";
}

PoseSkeleton::PoseSkeleton(Allocator& allocator) noexcept
    : names_(allocator), parents_(allocator), referenceLocal_(allocator),
      referenceComponent_(allocator), skeletonReferenceLocal_(allocator),
      meshToSkeleton_(allocator), skeletonToMesh_(allocator), retargetModes_(allocator),
      sockets_(allocator), virtualBones_(allocator), blendProfiles_(allocator) {
}

int32 PoseSkeleton::FindBone(Name name) const noexcept {
    for (usize bone = 0; bone < names_.Size(); ++bone) {
        if (names_[bone] == name) {
            return static_cast<int32>(bone);
        }
    }

    return -1;
}

int32 PoseSkeleton::FindSocket(Name name) const noexcept {
    for (usize socket = 0; socket < sockets_.Size(); ++socket) {
        if (sockets_[socket].name == name) {
            return static_cast<int32>(socket);
        }
    }

    return -1;
}

const PoseBlendProfile* PoseSkeleton::FindBlendProfile(Name name) const noexcept {
    for (const PoseBlendProfile& profile : blendProfiles_) {
        if (profile.name == name) {
            return &profile;
        }
    }

    return nullptr;
}

Result<void> PoseSkeleton::Build(const BoneHierarchy& meshBones, Span<const BoneSocket> meshSockets,
                                 const Skeleton& skeleton, PoseSkeleton& out,
                                 PoseSkeletonReport& report, SkeletonDiagnostic* failure) noexcept {
    report.warnings.Clear();
    if (skeleton.bones.bones.IsEmpty()) {
        // UE IsCompatibleMesh는 일치 본이 0개면 거부한다(Skeleton.cpp:722). Merge는 빈 스켈레톤을
        // 통과시키므로 먼저 본다.
        return FailSkeleton(failure, AssetDiagnosticCode::SkeletonMismatch,
                            ErrorCode::InvalidArgument, SkeletonIssue::MissingAncestor,
                            BoneHierarchyRole::Mesh, 0);
    }

    Allocator& allocator = out.names_.GetAllocator();
    BoneMergeResult merged(allocator);
    if (auto compatible = MergeBoneHierarchy(skeleton.bones, meshBones, merged, failure);
        !compatible) {
        return compatible;
    }

    const usize rawCount = meshBones.bones.Size();
    const usize skeletonCount = skeleton.bones.bones.Size();
    const usize capacity = rawCount + skeleton.virtualBones.Size();
    PoseSkeleton built(allocator);
    if (auto reserved = built.names_.TryReserve(capacity); !reserved) {
        return reserved;
    }

    if (auto reserved = built.parents_.TryReserve(capacity); !reserved) {
        return reserved;
    }

    if (auto reserved = built.referenceLocal_.TryReserve(capacity); !reserved) {
        return reserved;
    }

    if (auto reserved = built.referenceComponent_.TryReserve(capacity); !reserved) {
        return reserved;
    }

    if (auto reserved = built.meshToSkeleton_.TryReserve(capacity); !reserved) {
        return reserved;
    }

    if (auto resized = built.skeletonToMesh_.TryResize(skeletonCount); !resized) {
        return resized;
    }

    for (usize bone = 0; bone < skeletonCount; ++bone) {
        built.skeletonToMesh_[bone] = -1;
    }

    for (usize bone = 0; bone < rawCount; ++bone) {
        const BoneInfo& info = meshBones.bones[bone];
        const Transform3f local = meshBones.referencePose[bone].RoundToTransform3f();
        const Transform3f component = info.parentIndex < 0
                                          ? local
                                          : Transform3f::MultiplyDiscardShear(
                                                local, built.referenceComponent_[info.parentIndex]);
        const int32 mergedIndex = merged.meshToMerged[bone];
        const int32 skeletonBone =
            mergedIndex >= 0 && static_cast<usize>(mergedIndex) < skeletonCount ? mergedIndex : -1;
        // 용량을 미리 잡았으므로 아래 push는 실패하지 않는다.
        (void)built.names_.TryPushBack(info.name);
        (void)built.parents_.TryPushBack(info.parentIndex);
        (void)built.referenceLocal_.TryPushBack(local);
        (void)built.referenceComponent_.TryPushBack(component);
        (void)built.meshToSkeleton_.TryPushBack(skeletonBone);
        if (skeletonBone >= 0) {
            built.skeletonToMesh_[skeletonBone] = static_cast<int32>(bone);
        }
    }

    built.rawBoneCount_ = static_cast<uint32>(rawCount);
    for (usize index = 0; index < skeleton.virtualBones.Size(); ++index) {
        const VirtualBone& virtualBone = skeleton.virtualBones[index];
        const int32 source = built.FindBone(virtualBone.sourceBone);
        const int32 target = built.FindBone(virtualBone.targetBone);
        if (source < 0 || target < 0) {
            if (auto warned = AddWarning(report, PoseSkeletonWarningKind::VirtualBoneMissingBone,
                                         static_cast<uint32>(index), source < 0 ? 0u : 1u);
                !warned) {
                return warned;
            }

            continue;
        }

        if (built.names_.Size() + 1 > MeshMaxBones) {
            return FailSkeleton(failure, AssetDiagnosticCode::InvalidSkeletonData,
                                ErrorCode::CapacityExceeded, SkeletonIssue::TooManyBones,
                                BoneHierarchyRole::Mesh, static_cast<uint32>(index));
        }

        const Transform3f& sourceComponent = built.referenceComponent_[source];
        const Transform3f local =
            built.referenceComponent_[target].RelativeToDiscardShear(sourceComponent);
        PoseVirtualBone entry;
        entry.bone = static_cast<uint16>(built.names_.Size());
        entry.source = static_cast<uint16>(source);
        entry.target = static_cast<uint16>(target);
        if (auto pushed = built.virtualBones_.TryPushBack(entry); !pushed) {
            return pushed;
        }

        (void)built.names_.TryPushBack(virtualBone.name);
        (void)built.parents_.TryPushBack(source);
        (void)built.referenceLocal_.TryPushBack(local);
        (void)built.referenceComponent_.TryPushBack(
            Transform3f::MultiplyDiscardShear(local, sourceComponent));
        (void)built.meshToSkeleton_.TryPushBack(-1);
    }

    if (auto reserved = built.retargetModes_.TryReserve(built.names_.Size()); !reserved) {
        return reserved;
    }

    for (usize bone = 0; bone < built.names_.Size(); ++bone) {
        const int32 skeletonBone = built.meshToSkeleton_[bone];
        const BoneTranslationRetarget mode =
            skeletonBone >= 0 && static_cast<usize>(skeletonBone) < skeleton.retargetModes.Size()
                ? skeleton.retargetModes[skeletonBone]
                : BoneTranslationRetarget::Animation;
        (void)built.retargetModes_.TryPushBack(mode);
    }

    if (auto reserved = built.skeletonReferenceLocal_.TryReserve(built.names_.Size()); !reserved) {
        return reserved;
    }

    for (usize bone = 0; bone < built.names_.Size(); ++bone) {
        const int32 skeletonBone = built.meshToSkeleton_[bone];
        (void)built.skeletonReferenceLocal_.TryPushBack(
            skeletonBone >= 0 ? skeleton.bones.referencePose[skeletonBone].RoundToTransform3f()
                              : built.referenceLocal_[bone]);
    }

    if (auto placed = built.PlaceVirtualBonesOnSkeleton(); !placed) {
        return placed;
    }

    auto addSocket = [&](const BoneSocket& socket) noexcept -> Result<void> {
        PoseSocket entry;
        entry.name = socket.name;
        entry.bone = built.FindBone(socket.boneName);
        entry.local = SocketLocal(socket);
        entry.forceAlwaysAnimated = socket.forceAlwaysAnimated;
        const uint32 index = static_cast<uint32>(built.sockets_.Size());
        if (auto pushed = built.sockets_.TryPushBack(entry); !pushed) {
            return pushed;
        }

        if (entry.bone < 0) {
            return AddWarning(report, PoseSkeletonWarningKind::SocketMissingBone, index, 0);
        }

        return Result<void>::Success();
    };

    // 메시 소켓, 이어서 메시에 같은 이름이 없는 스켈레톤 소켓(UE GetActiveSocketList).
    for (const BoneSocket& socket : meshSockets) {
        if (auto added = addSocket(socket); !added) {
            return added;
        }
    }

    for (const BoneSocket& socket : skeleton.sockets) {
        if (IsSocketOnMesh(meshSockets, socket.name)) {
            continue;
        }

        if (auto added = addSocket(socket); !added) {
            return added;
        }
    }

    if (auto reserved = built.blendProfiles_.TryReserve(skeleton.blendProfiles.Size()); !reserved) {
        return reserved;
    }

    for (const BoneBlendProfile& source : skeleton.blendProfiles) {
        // 컴포지션과 관성 블렌드가 쓰지 못하는 방식이다. 애니메이션 블렌드는 스켈레톤에서 읽는다.
        if (source.mode == BoneBlendProfileMode::BlendMask) {
            continue;
        }

        PoseBlendProfile profile(allocator);
        profile.name = source.name;
        profile.mode = source.mode;
        if (auto sized = profile.scales.TryResize(built.names_.Size()); !sized) {
            return sized;
        }

        for (float& scale : profile.scales) {
            scale = 1.0f;
        }

        // 스켈레톤에는 있고 이 메시에는 없는 본이 흔하므로 알리지 않는다(UE FillBoneScalesArray).
        for (const BoneBlendScale& bone : source.bones) {
            if (const int32 index = built.FindBone(bone.boneName); index >= 0) {
                profile.scales[static_cast<usize>(index)] = bone.scale;
            }
        }

        (void)built.blendProfiles_.TryPushBack(Move(profile));
    }

    out = Move(built);
    return Result<void>::Success();
}

Result<void> PoseSkeleton::PlaceVirtualBonesOnSkeleton() noexcept {
    if (virtualBones_.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<Transform3f> component(names_.GetAllocator());
    if (auto reserved = component.TryReserve(names_.Size()); !reserved) {
        return reserved;
    }

    const auto addComponent = [&](usize bone) noexcept {
        const int32 parent = parents_[bone];
        const Transform3f& local = skeletonReferenceLocal_[bone];
        // 용량을 미리 잡았으므로 실패하지 않는다.
        (void)component.TryPushBack(
            parent < 0 ? local : Transform3f::MultiplyDiscardShear(local, component[parent]));
    };
    for (usize bone = 0; bone < rawBoneCount_; ++bone) {
        addComponent(bone);
    }

    // 가상 본은 원본 본 뒤에 순서대로 있고, 앞의 가상 본을 원본이나 대상으로 가리킬 수 있다.
    for (const PoseVirtualBone& virtualBone : virtualBones_) {
        skeletonReferenceLocal_[virtualBone.bone] =
            component[virtualBone.target].RelativeToDiscardShear(component[virtualBone.source]);
        addComponent(virtualBone.bone);
    }

    return Result<void>::Success();
}

Result<void> BuildPoseSkeleton(const SkeletalMesh& mesh, const Skeleton& skeleton,
                               PoseSkeleton& out, PoseSkeletonReport& report,
                               SkeletonDiagnostic* failure) noexcept {
    return PoseSkeleton::Build(mesh.bones, mesh.sockets.View(), skeleton, out, report, failure);
}

Result<void> BuildPoseSkeleton(const Skeleton& skeleton, PoseSkeleton& out,
                               PoseSkeletonReport& report, SkeletonDiagnostic* failure) noexcept {
    return PoseSkeleton::Build(skeleton.bones, {}, skeleton, out, report, failure);
}

} // namespace rocks
