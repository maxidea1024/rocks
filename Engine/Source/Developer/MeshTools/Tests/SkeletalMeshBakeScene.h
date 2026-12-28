#pragma once

#include "SkeletalMeshReductionScene.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.generated.h>
#include <Core/Memory/UniquePtr.h>

// 뺀 본의 pose를 굽는 시험의 장면이다(Docs/Design/MeshAnimationAssets 6.8.7절): 스킨 메시 장면에
// 스켈레톤과 클립 패키지를 더하고, 처리기에 그 패키지를 여는 길을 준다.
//
// 사용 예:
//   CookScene scene;
//   REQUIRE(scene.ready && MakeReduced(scene, 1));
//   BakeAssets assets(scene);
//   const ObjectHandle skeleton = assets.AddSkeleton(SkeletonSeed);
//   REQUIRE(assets.UseSkeleton(skeleton));
//   REQUIRE(assets.AddClip(ClipSeed, skeleton, 1, Vec3(1.0f, 2.0f, 40.0f)));
namespace rocks::test::skeletal_mesh_bake_test {

using namespace rocks::test::skeletal_mesh_reduction_test;
using rocks::test::skeletal_mesh_cook_test::MeshId;

inline constexpr uint64 SkeletonSeed = 0xba01;
inline constexpr uint64 OtherSkeletonSeed = 0xba02;
inline constexpr uint64 ClipSeed = 0xba11;
inline constexpr uint64 OtherClipSeed = 0xba12;
inline constexpr uint64 AbsentSeed = 0xba99;

// 메시가 기대는 스켈레톤·클립 패키지들이다. scene보다 먼저 사라져야 한다(뒤에 선언한다).
class BakeAssets final : public CookDependencyOpener {
public:
    explicit BakeAssets(CookScene& scene) noexcept : scene_(scene), entries_(scene.allocator) {
        scene.dependencies = this;
    }

    ~BakeAssets() noexcept {
        scene_.dependencies = nullptr;
    }

    BakeAssets(const BakeAssets&) = delete;
    BakeAssets& operator=(const BakeAssets&) = delete;

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic*) noexcept override {
        Entry* const entry = Find(id);
        if (entry == nullptr) {
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        ++entry->opens;
        return Result<ObjectHandle>::Success(entry->package.Handle());
    }

    PackageBulkSource* BulkSource(AssetId id) noexcept override {
        Entry* const entry = Find(id);
        return entry != nullptr && entry->opens != 0 ? &entry->bulk : nullptr;
    }

    // 메시와 같은 이름의 본 SheetBones개를 사슬로 둔 스켈레톤이다(실패하면 null handle).
    ObjectHandle
    AddSkeleton(uint64 seed,
                BoneTranslationRetarget mode = BoneTranslationRetarget::Animation) noexcept {
        return Add<Skeleton>(seed, [&](Skeleton& skeleton, ObjectHandle, Entry&) noexcept {
            if (!ChainBones(scene_.names, SheetBones, skeleton.bones)) {
                return false;
            }

            for (uint32 bone = 0; bone < SheetBones; ++bone) {
                if (!skeleton.retargetModes.TryPushBack(mode)) {
                    return false;
                }
            }

            return true;
        });
    }

    // skeleton의 클립이다. 본 bone만 움직인다: 첫 프레임의 이동이 first이고, 다음 프레임은 멀리
    // 떨어진 값이다. 회전과 크기는 단위다.
    bool AddClip(uint64 seed, ObjectHandle skeleton, uint32 bone, const Vec3& first,
                 AdditiveType additive = AdditiveType::None) noexcept {
        return !Add<AnimationClip>(seed, [&](AnimationClip& clip, ObjectHandle handle,
                                             Entry& entry) noexcept {
                    char text[16] = {};
                    ClipSource source(scene_.allocator);
                    source.frameCount = 1;
                    ClipTrack track(scene_.allocator);
                    track.bone = animation_test::Intern(
                        scene_.names, animation_test::LetterName('b', bone, text));
                    clip.additive.type = additive;
                    return track.translation.TryPushBack(first).IsOk() &&
                           track.translation.TryPushBack(Vec3(9000.0f, 0.0f, 0.0f)).IsOk() &&
                           track.rotation.TryPushBack(Quat::Identity()).IsOk() &&
                           track.scale.TryPushBack(Vec3(1.0f, 1.0f, 1.0f)).IsOk() &&
                           source.tracks.TryPushBack(Move(track)).IsOk() &&
                           StoreClipSource(source, entry.bulk, scene_.names, clip.source).IsOk() &&
                           scene_.editor
                               ->SetReference(scene_.EditorAccess(), handle, clip.skeleton,
                                              skeleton)
                               .IsOk();
                }).IsNull();
    }

    // 메시의 스켈레톤을 정한다.
    bool UseSkeleton(ObjectHandle skeleton) noexcept {
        return scene_.Edit([&](SkeletalMesh& value) noexcept {
            return scene_.editor
                ->SetReference(scene_.EditorAccess(), scene_.mesh, value.skeleton, skeleton)
                .IsOk();
        });
    }

    // seed 패키지를 연 횟수다.
    uint32 Opens(uint64 seed) noexcept {
        const Entry* const entry = Find(MeshId(seed));
        return entry != nullptr ? entry->opens : 0;
    }

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : bulk(allocator) {
        }

        AssetId asset{};
        RootRef<Package> package;
        MemoryBulkSource bulk;
        uint32 opens = 0;
    };

    Entry* Find(AssetId id) noexcept {
        for (const UniquePtr<Entry>& entry : entries_) {
            if (entry->asset == id) {
                return entry.Get();
            }
        }

        return nullptr;
    }

    // 새 패키지에 대표 객체 T를 만들고 fill(값, handle, entry)로 채운다.
    template <class T, class Fn>
    ObjectHandle Add(uint64 seed, Fn&& fill) noexcept {
        ObjectRegistry& registry = *scene_.editor;
        const ObjectAccessContext access = scene_.EditorAccess();
        auto entry = UniquePtr<Entry>::TryMake(scene_.allocator, scene_.allocator);
        auto package = NewPackage(registry, access, MeshId(seed), PackageKind::Editor);
        if (!entry || !package) {
            return ObjectHandle{};
        }

        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), package.Value().Handle(), "");
        if (!created) {
            return ObjectHandle{};
        }

        const ObjectHandle handle = created.Value().Handle();
        auto borrowed = registry.ResolveForWrite<T>(access, handle);
        if (!borrowed) {
            return ObjectHandle{};
        }

        auto value = borrowed.Value().Get();
        Entry& made = *entry.Value();
        made.asset = MeshId(seed);
        made.package = Move(package.Value());
        return value && fill(*value.Value(), handle, made) &&
                       entries_.TryPushBack(Move(entry.Value()))
                   ? handle
                   : ObjectHandle{};
    }

    CookScene& scene_;
    Array<UniquePtr<Entry>> entries_;
};

// LOD lod가 본 bone을 빼며 클립 bakePose·bakePoseOverride를 굽게 한다(0이면 비운다).
inline bool BakeLod(CookScene& scene, uint32 lod, uint32 bone, uint64 bakePose,
                    uint64 bakePoseOverride = 0) noexcept {
    return scene.Edit([&](SkeletalMesh& value) noexcept {
        SkeletalMeshSourceLod& source = value.sourceLods[lod];
        const AssetId clip = bakePose != 0 ? MeshId(bakePose) : AssetId{};
        const AssetId over = bakePoseOverride != 0 ? MeshId(bakePoseOverride) : AssetId{};
        return source.bonesToRemove.TryPushBack(value.bones.bones[bone].name).IsOk() &&
               source.bakePose.TryAssign(clip, "").IsOk() &&
               source.bakePoseOverride.TryAssign(over, "").IsOk();
    });
}

} // namespace rocks::test::skeletal_mesh_bake_test
