#include <MeshTools/SkeletalMeshBakePose.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationTools/AnimationClipAnalysis.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Memory.h>

#include "SkeletalMeshLodChoice.h"

// 굽는 pose 읽기(Docs/Design/MeshAnimationAssets 6.8.7절 3·4)다.
namespace rocks {

namespace {

namespace skeletal_mesh_bake_pose {

// LOD가 고른 클립 하나다. 여러 LOD가 같은 클립을 고르면 하나다.
struct Clip {
    explicit Clip(Allocator& allocator) noexcept : reference(allocator) {
    }

    SoftObjectRef<AnimationClip> reference;
    ObjectHandle clip{};
    bool opened = false;
    bool matches = false;
    uint32 pose = MeshNoIndex;
};

// LOD가 볼 클립의 번호다. 차례는 bakePoseOverride, bakePose다.
struct Request {
    uint32 clips[2] = {MeshNoIndex, MeshNoIndex};
    bool read = false;
};

struct Reader {
    const SkeletalMeshBakePoseInput& input;
    Allocator& allocator;
    AssetDiagnostic* failure;
    Array<Clip> clips;
    Array<Request> requests;
    ObjectHandle skeleton{};
};

Result<void> Fail(const Reader& reader, AssetId clip, AssetDiagnosticCode code, ErrorCode error,
                  uint64 detail = 0) noexcept {
    return FailAsset<void>(reader.failure,
                           error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code,
                           error, reader.input.asset, 0, detail, clip);
}

Result<uint32> AddClip(Reader& reader, const SoftObjectRef<AnimationClip>& reference) noexcept {
    if (reference.IsNull()) {
        return Result<uint32>::Success(MeshNoIndex);
    }

    for (usize index = 0; index < reader.clips.Size(); ++index) {
        if (reader.clips[index].reference == reference) {
            return Result<uint32>::Success(static_cast<uint32>(index));
        }
    }

    Clip clip(reader.allocator);
    if (auto copied = clip.reference.TryAssign(reference); !copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    if (auto pushed = reader.clips.TryPushBack(Move(clip)); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(reader.clips.Size() - 1));
}

// 읽을 LOD를 고른다: 모두, 또는 input.lod와 그것이 줄이는 앞 LOD들이다.
void ChooseLods(Reader& reader, const SkeletalMesh& mesh) noexcept {
    const uint32 only = reader.input.lod;
    if (only == MeshNoIndex) {
        for (Request& request : reader.requests) {
            request.read = true;
        }

        return;
    }

    // 기준은 앞 LOD라 끝난다.
    for (uint32 lod = only; lod != MeshNoIndex;
         lod = ChooseSkeletalLodBuild(mesh, lod).reduceFrom) {
        reader.requests[lod].read = true;
    }
}

// 굽는 LOD가 볼 클립을 모은다. 여기서만 메시를 빌리고, 패키지는 빌림이 끝난 뒤에 연다.
Result<void> CollectRequests(Reader& reader) noexcept {
    const SkeletalMeshBakePoseInput& input = reader.input;
    auto borrowed = input.registry->Resolve<SkeletalMesh>(*input.access, input.mesh);
    if (!borrowed) {
        return Fail(reader, {}, AssetDiagnosticCode::None, borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Fail(reader, {}, AssetDiagnosticCode::None, value.Error());
    }

    const SkeletalMesh& mesh = *value.Value();
    reader.skeleton = mesh.skeleton.Handle();
    if (input.lod != MeshNoIndex && input.lod >= mesh.sourceLods.Size()) {
        return Fail(reader, {}, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    if (auto resized = reader.requests.TryResize(mesh.sourceLods.Size()); !resized) {
        return Fail(reader, {}, AssetDiagnosticCode::None, resized.Error());
    }

    ChooseLods(reader, mesh);
    for (uint32 lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        Request& request = reader.requests[lod];
        if (request.read && SkeletalMeshLodBakesPose(mesh, lod)) {
            const SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
            auto first = AddClip(reader, source.bakePoseOverride);
            auto second = AddClip(reader, source.bakePose);
            if (!first || !second) {
                return Fail(reader, {}, AssetDiagnosticCode::None,
                            !first ? first.Error() : second.Error());
            }

            request.clips[0] = first.Value();
            request.clips[1] = second.Value();
        }
    }

    if (reader.clips.IsEmpty()) {
        return Result<void>::Success();
    }

    if (input.bulk == nullptr || input.dependencies == nullptr) {
        return Fail(reader, {}, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 쿠킹은 읽은 메시를 아직 검사하지 않은 채 부른다.
    SkeletonDiagnostic invalid;
    if (auto valid = ValidateBoneHierarchy(mesh.bones, reader.allocator, &invalid); !valid) {
        return Fail(reader, {}, AssetDiagnosticCode::InvalidSkeletonData, valid.Error(),
                    invalid.index);
    }

    return Result<void>::Success();
}

// 클립 패키지를 열고 스켈레톤이 메시의 것인지 본다.
Result<void> OpenClip(Reader& reader, Clip& clip) noexcept {
    const SkeletalMeshBakePoseInput& input = reader.input;
    ObjectRegistry& registry = *input.registry;
    const AssetId id = clip.reference.asset;
    ObjectHandle package = input.package;
    if (id != input.asset) {
        auto opened = input.dependencies->Open(id, nullptr);
        if (!opened) {
            return Fail(reader, id, AssetDiagnosticCode::MissingDependency, opened.Error());
        }

        package = opened.Value();
    }

    auto found = registry.FindObject(*input.access, package, clip.reference.objectPath.View());
    if (!found) {
        return Fail(reader, id, AssetDiagnosticCode::MissingDependency, found.Error());
    }

    auto type = registry.AcquireType(*input.access, found.Value());
    if (!type || type.Value().Id() != TypeIdOf<AnimationClip>()) {
        return Fail(reader, id, AssetDiagnosticCode::MissingDependency,
                    type ? ErrorCode::TypeMismatch : type.Error());
    }

    auto borrowed = registry.Resolve<AnimationClip>(*input.access, found.Value());
    if (!borrowed) {
        return Fail(reader, id, AssetDiagnosticCode::None, borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Fail(reader, id, AssetDiagnosticCode::None, value.Error());
    }

    clip.clip = found.Value();
    clip.opened = true;
    clip.matches = !reader.skeleton.IsNull() && value.Value()->skeleton.Handle() == reader.skeleton;
    return Result<void>::Success();
}

// 첫 프레임을 푸는 재료다. RunWithDeterministicFloatingPoint 안에서 쓴다.
struct Evaluation {
    const PoseSkeleton& bones;
    const ClipBinding& binding;
    const ClipPlayback& playback;
    const RequiredBones& required;
    Pose& pose;
    Span<Transform3f> component;
};

bool SameTransform(const Transform3f& a, const Transform3f& b) noexcept {
    return platform::MemoryEquals(&a, &b, sizeof(Transform3f));
}

Result<void> Evaluate(Reader& reader, const SkeletalMesh& mesh, const Skeleton& skeleton,
                      const AnimationClip& clip, AssetId id, const ClipPlayback& playback,
                      Array<Transform>& out) noexcept {
    Allocator& allocator = reader.allocator;
    PoseSkeleton bones(allocator);
    PoseSkeletonReport skeletonReport(allocator);
    SkeletonDiagnostic invalid;
    if (auto built = BuildPoseSkeleton(mesh, skeleton, bones, skeletonReport, &invalid); !built) {
        return Fail(reader, {}, invalid.code, built.Error(), invalid.index);
    }

    ClipBinding binding(allocator);
    ClipBindingReport bindingReport(allocator);
    if (auto bound = BuildClipBinding(bones, skeleton, playback, clip.retargetSource, binding,
                                      bindingReport);
        !bound) {
        return Fail(reader, id, AssetDiagnosticCode::None, bound.Error());
    }

    const uint32 count = bones.RawBoneCount();
    Array<uint16> all(allocator);
    if (auto reserved = all.TryReserve(count); !reserved) {
        return Fail(reader, {}, AssetDiagnosticCode::None, reserved.Error());
    }

    for (uint32 bone = 0; bone < count; ++bone) {
        (void)all.TryPushBack(static_cast<uint16>(bone));
    }

    RequiredBones required(allocator);
    Pose reference(allocator);
    Pose pose(allocator);
    Array<Transform3f> component(allocator);
    if (auto built = BuildBoneChains(bones, all.View(), required); !built) {
        return Fail(reader, {}, AssetDiagnosticCode::None, built.Error());
    }

    if (!reference.Reset(bones) || !pose.Reset(bones) || !component.TryResize(bones.BoneCount()) ||
        !out.TryReserve(count)) {
        return Fail(reader, {}, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
    }

    Evaluation evaluation{bones, binding, playback, required, pose, component.View()};
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            auto& run = *static_cast<Evaluation*>(context);
            // 첫 프레임이라 보간이 없다. 루트는 빠지지 않으므로 root motion 설정은 상관없다.
            ClipPoseContext first;
            first.interpolation = ClipInterpolation::Step;
            EvaluateClipPose(run.bones, run.binding, run.playback, run.required, first,
                             run.pose.Local(), run.component);
        },
        &evaluation);

    // 재생 pose는 float다. 기준 pose와 같으면 반올림 없는 기준 pose를 쓴다.
    for (uint32 bone = 0; bone < count; ++bone) {
        const Transform3f& local = pose.Local()[bone];
        (void)out.TryPushBack(
            SameTransform(local, reference.Local()[bone])
                ? mesh.bones.referencePose[bone]
                : Transform(Quatd(local.rotation), Vec3d(local.translation), Vec3d(local.scale)));
    }

    return Result<void>::Success();
}

// 연 클립의 첫 프레임을 푼다.
Result<void> ReadPose(Reader& reader, const Clip& clip, Array<Transform>& out) noexcept {
    const SkeletalMeshBakePoseInput& input = reader.input;
    ObjectRegistry& registry = *input.registry;
    const AssetId id = clip.reference.asset;
    PackageBulkSource* const bulk =
        id == input.asset ? input.bulk : input.dependencies->BulkSource(id);
    NamePool* const names = registry.Names();
    if (bulk == nullptr || names == nullptr) {
        return Fail(reader, id, AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound);
    }

    auto meshBorrow = registry.Resolve<SkeletalMesh>(*input.access, input.mesh);
    auto skeletonBorrow = registry.Resolve<Skeleton>(*input.access, reader.skeleton);
    auto clipBorrow = registry.Resolve<AnimationClip>(*input.access, clip.clip);
    if (!meshBorrow || !skeletonBorrow || !clipBorrow) {
        return Fail(reader, id, AssetDiagnosticCode::None,
                    !meshBorrow       ? meshBorrow.Error()
                    : !skeletonBorrow ? skeletonBorrow.Error()
                                      : clipBorrow.Error());
    }

    auto mesh = meshBorrow.Value().Get();
    auto skeleton = skeletonBorrow.Value().Get();
    auto value = clipBorrow.Value().Get();
    if (!mesh || !skeleton || !value) {
        return Fail(reader, id, AssetDiagnosticCode::None,
                    !mesh       ? mesh.Error()
                    : !skeleton ? skeleton.Error()
                                : value.Error());
    }

    ClipSource source(reader.allocator);
    ClipDiagnostic invalid;
    if (auto loaded = LoadClipSource(value.Value()->source, *bulk, *names, source, &invalid);
        !loaded) {
        return Fail(reader, id, invalid.code, loaded.Error(),
                    invalid.index == ClipNoIndex ? 0 : invalid.index);
    }

    ClipPlayback playback(reader.allocator);
    if (auto built =
            BuildClipAnalysisPlayback(source, *skeleton.Value(), ClipInterpolation::Step, playback);
        !built) {
        return Fail(reader, id, AssetDiagnosticCode::InvalidClipData, built.Error());
    }

    return Evaluate(reader, *mesh.Value(), *skeleton.Value(), *value.Value(), id, playback, out);
}

// LOD 하나의 클립을 골라 pose 번호를 정한다. 고른 클립의 pose는 한 번만 읽는다.
Result<void> ReadLod(Reader& reader, const Request& request, SkeletalMeshBakePoses& out) noexcept {
    SkeletalMeshBakePoses::Lod lod;
    lod.read = request.read;
    for (const uint32 index : request.clips) {
        if (index == MeshNoIndex) {
            continue;
        }

        Clip& clip = reader.clips[index];
        if (!clip.opened) {
            if (auto opened = OpenClip(reader, clip); !opened) {
                return opened;
            }
        }

        lod.mismatched = !clip.matches;
        if (!clip.matches) {
            continue;
        }

        if (clip.pose == MeshNoIndex) {
            Array<Transform> pose(out.poses.GetAllocator());
            if (auto read = ReadPose(reader, clip, pose); !read) {
                return read;
            }

            clip.pose = static_cast<uint32>(out.poses.Size());
            if (auto pushed = out.poses.TryPushBack(Move(pose)); !pushed) {
                return Fail(reader, {}, AssetDiagnosticCode::None, pushed.Error());
            }
        }

        lod.pose = clip.pose;
        break;
    }

    auto pushed = out.lods.TryPushBack(lod);
    return pushed ? Result<void>::Success()
                  : Fail(reader, {}, AssetDiagnosticCode::None, pushed.Error());
}

} // namespace skeletal_mesh_bake_pose

} // namespace

Span<const Transform> SkeletalMeshBakePoses::PoseOf(uint32 lod) const noexcept {
    return lod < lods.Size() && lods[lod].pose < poses.Size() ? poses[lods[lod].pose].View()
                                                              : Span<const Transform>{};
}

bool SkeletalMeshLodBakesPose(const SkeletalMesh& mesh, uint32 lod) noexcept {
    const SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
    if ((source.bakePose.IsNull() && source.bakePoseOverride.IsNull()) ||
        !ChooseSkeletalLodBuild(mesh, lod).IsCooked()) {
        return false;
    }

    for (const Name& name : source.bonesToRemove) {
        const int32 bone = FindBoneIndex(mesh.bones, name);
        if (bone >= 0 && mesh.bones.bones[static_cast<usize>(bone)].parentIndex != NoParentBone) {
            return true;
        }
    }

    return false;
}

Result<void> ReadSkeletalMeshBakePoses(const SkeletalMeshBakePoseInput& input,
                                       SkeletalMeshBakePoses& out,
                                       AssetDiagnostic* failure) noexcept {
    using namespace skeletal_mesh_bake_pose;
    Allocator& allocator = out.lods.GetAllocator();
    if (input.registry == nullptr || input.access == nullptr) {
        return FailAsset<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                               input.asset);
    }

    Reader reader{input, allocator, failure, Array<Clip>(allocator), Array<Request>(allocator)};
    if (auto collected = CollectRequests(reader); !collected) {
        return collected;
    }

    SkeletalMeshBakePoses read(allocator);
    for (const Request& request : reader.requests) {
        if (auto done = ReadLod(reader, request, read); !done) {
            return done;
        }
    }

    out = Move(read);
    return Result<void>::Success();
}

} // namespace rocks
