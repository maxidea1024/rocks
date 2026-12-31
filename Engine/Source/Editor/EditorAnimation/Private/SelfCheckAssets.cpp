#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SelfCheckAssets.h"

#include "AssetObject.h"
#include "EditorAnimationLog.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

namespace self_check_assets {

// 마지막 본의 이름과 기준 자세다.
struct LastBone {
    Name name;
    Transform rest;
};

Result<LastBone> ReadLastBone(EditorPackageSet& packages, ObjectHandle skeleton) noexcept {
    LastBone bone;
    const auto read = ReadObject<Skeleton>(
        packages.Registry(), packages.Access(), skeleton, [&bone](const Skeleton& value) noexcept {
            const BoneHierarchy& bones = value.bones;
            const usize count = bones.bones.Size();
            if (count == 0 || bones.referencePose.Size() != count) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            bone = {.name = bones.bones[count - 1].name, .rest = bones.referencePose[count - 1]};
            return Result<void>::Success();
        });
    return read ? Result<LastBone>::Success(bone) : Result<LastBone>::Failure(read.Error());
}

Result<void> FillTurn(const LastBone& bone, const SelfCheckTurn& turn, ClipSource& source,
                      Allocator& allocator) noexcept {
    ClipTrack track(allocator);
    track.bone = bone.name;
    auto filled = track.translation.TryPushBack(Vec3(bone.rest.translation));
    if (filled) {
        filled = track.scale.TryPushBack(Vec3(bone.rest.scale));
    }

    for (uint32 key = 0; filled && key < source.KeyCount(); ++key) {
        const float alpha = static_cast<float>(key) / static_cast<float>(source.frameCount);
        const float degrees = math::Lerp(turn.from, turn.to, alpha);
        const Quat bend = Quat::FromUnitAxisAngle(Vec3::Right(), math::DegreesToRadians(degrees));
        filled = track.rotation.TryPushBack(Quat(bone.rest.rotation) * bend);
    }

    return filled ? source.tracks.TryPushBack(Move(track)) : Move(filled);
}

// bulk에 있는 키를 새 에셋의 저장소로 옮긴다.
Result<void> StageKeys(const AssetCreateInitArgs& args, MemoryBulkSource& bulk,
                       BulkDataRef& ref) noexcept {
    const auto bytes = bulk.ReadBulk(ref);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    Array<uint8> copy(args.packages.Registry().ObjectAllocator());
    if (auto copied = copy.TryAppend(bytes.Value()); !copied) {
        return copied;
    }

    const auto staged = args.packages.StageBulk(args.asset, Move(copy));
    if (!staged) {
        return Result<void>::Failure(staged.Error());
    }

    ref = staged.Value();
    return Result<void>::Success();
}

Result<void> WriteTurn(const AssetCreateInitArgs& args, ObjectHandle skeleton,
                       const ClipSource& source, Allocator& allocator) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    const ObjectAccessContext access = args.packages.Access();
    if (registry.Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    MemoryBulkSource bulk(allocator);
    ClipSourceData data(registry.ObjectAllocator());
    if (auto stored = StoreClipSource(source, bulk, *registry.Names(), data); !stored) {
        return stored;
    }

    for (ClipBoneTrack& track : data.boneTracks) {
        BulkDataRef* const refs[] = {&track.translation, &track.rotation, &track.scale};
        for (BulkDataRef* const ref : refs) {
            if (auto staged = StageKeys(args, bulk, *ref); !staged) {
                return staged;
            }
        }
    }

    return WriteObject<AnimationClip>(
        registry, access, args.object, [&](AnimationClip& clip) noexcept {
            clip.source = Move(data);
            return registry.SetReference(access, args.object, clip.skeleton, skeleton);
        });
}

// 메시의 스켈레톤 에셋이다.
Result<AssetId> SkeletonOfMesh(EditorPackageSet& packages, AssetId mesh) noexcept {
    const auto object = OpenAssetObject(packages, mesh);
    if (!object) {
        return Result<AssetId>::Failure(object.Error());
    }

    ObjectHandle skeleton;
    const auto read =
        ReadObject<SkeletalMesh>(packages.Registry(), packages.Access(), object.Value(),
                                 [&](const SkeletalMesh& value) noexcept {
                                     skeleton = value.skeleton.Handle();
                                     return Result<void>::Success();
                                 });
    return read ? AssetOfObject(packages, skeleton) : Result<AssetId>::Failure(read.Error());
}

} // namespace self_check_assets

void ExpectSelfCheck(bool condition, StringView editor, StringView check, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorAnimation, "{Editor} self check failed: {Check}", editor, check);
        passed = false;
    }
}

Result<ObjectHandle> MakeSelfCheckAsset(EditorAssetSession& session, StringView path, TypeId type,
                                        const AssetCreateInitializer& init,
                                        Allocator& allocator) noexcept {
    AssetOperationReport report(allocator);
    const auto created = session.CreateAsset(path, type, init, report);
    return created ? OpenAssetObject(session.Packages(), report.id)
                   : Result<ObjectHandle>::Failure(created.Error());
}

Result<ObjectHandle> MakeSelfCheckClip(EditorAssetSession& session, StringView path,
                                       ObjectHandle skeleton, uint32 frames,
                                       Allocator& allocator) noexcept {
    return MakeSelfCheckAsset(
        session, path, ObjectTypeIdOf<AnimationClip>(),
        AssetCreateInitializer::CreateLambda(
            [skeleton, frames](const AssetCreateInitArgs& args) noexcept {
                ObjectRegistry& registry = args.packages.Registry();
                const ObjectAccessContext access = args.packages.Access();
                return WriteObject<AnimationClip>(
                    registry, access, args.object, [&](AnimationClip& clip) noexcept {
                        clip.source.frameCount = frames;
                        return registry.SetReference(access, args.object, clip.skeleton, skeleton);
                    });
            }),
        allocator);
}

Result<ObjectHandle> MakeSelfCheckTurnClip(EditorAssetSession& session, StringView path,
                                           ObjectHandle skeleton, uint32 frames,
                                           const SelfCheckTurn& turn,
                                           Allocator& allocator) noexcept {
    using namespace self_check_assets;
    if (frames == 0) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    const auto bone = ReadLastBone(session.Packages(), skeleton);
    if (!bone) {
        return Result<ObjectHandle>::Failure(bone.Error());
    }

    ClipSource source(allocator);
    source.frameCount = frames;
    if (auto filled = FillTurn(bone.Value(), turn, source, allocator); !filled) {
        return Result<ObjectHandle>::Failure(filled.Error());
    }

    return MakeSelfCheckAsset(
        session, path, ObjectTypeIdOf<AnimationClip>(),
        AssetCreateInitializer::CreateLambda([&](const AssetCreateInitArgs& args) noexcept {
            return WriteTurn(args, skeleton, source, allocator);
        }),
        allocator);
}

Result<AssetId> MakeSelfCheckMeshSample(const SkeletonAssetCreateServices& services,
                                        const AssetEditorSampleArgs& args,
                                        const SkeletonAssetKind& kind,
                                        const SelfCheckMeshWriter& writeMesh) noexcept {
    EditorAssetSession* const session = services.extensions.AssetSession();
    if (session == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    const auto skeleton = self_check_assets::SkeletonOfMesh(session->Packages(), args.skeletalMesh);
    if (!skeleton) {
        return Result<AssetId>::Failure(skeleton.Error());
    }

    const SkeletonAssetKind sample{
        .type = kind.type,
        .defaultName = kind.defaultName,
        .failed = kind.failed,
        .fill = SkeletonAssetKind::Fill::CreateLambda(
            [&](const AssetCreateInitArgs& init, ObjectHandle object) noexcept {
                auto filled = kind.fill.Execute(init, object);
                return filled ? writeMesh.Execute(init, args.skeletalMesh) : Move(filled);
            })};
    return CreateSkeletonAsset(services, {.path = args.path, .type = kind.type}, skeleton.Value(),
                               sample);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
