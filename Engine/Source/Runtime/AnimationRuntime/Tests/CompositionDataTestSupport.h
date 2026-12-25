#pragma once

#include <Animation/Tests/CompositionTestSupport.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

// 쿠킹 패키지에서 재생 자료를 읽는 시험이 함께 쓰는 장면이다(Docs/Design/AnimationComposition 4.5,
// 6.10절).
namespace rocks::test::composition_data_fixture {

using namespace rocks::composition_test;

// 시험 클립의 트랙이 묶인 스켈레톤 본(head)이다.
inline constexpr uint16 AnimatedBone = 3;
// AnimationCompositionData::clips의 번호다. Base는 가산 시험에서 뒤에 붙는 기준 클립이다.
inline constexpr uint32 Swing = 0;
inline constexpr uint32 Recover = 1;
inline constexpr uint32 Base = 2;
// 길이를 허용 오차 안에서 넘는 초과(초)다.
inline constexpr float SmallExcess = 0.00005f;
inline constexpr usize MaxAssets = 6;

// 본 하나를 (marker, 0, 0)에 두는 30 fps 재생 데이터를 clip에 넣는다.
inline bool StoreMarkerPlayback(Allocator& allocator, MemoryBulkSource& bulk, AnimationClip& clip,
                                uint32 samples, float marker) noexcept {
    ClipPlayback playback(allocator);
    playback.sampleRate = Rate(30);
    playback.sampleCount = samples;
    ClipPlaybackTrack track(allocator);
    return track.translation.TryPushBack(Vec3(marker, 0.0f, 0.0f)) &&
           track.rotation.TryPushBack(Quat::Identity()) && track.scale.TryPushBack(Vec3::One()) &&
           playback.trackToBone.TryPushBack(AnimatedBone) &&
           playback.tracks.TryPushBack(Move(track)) &&
           StoreClipPlayback(playback, bulk, clip.playback).IsOk();
}

// 에디터 Registry의 컴포지션 장면을 쿠킹 패키지로 쓰고 다른 Registry에 로드한다. 로드하기 전에
// 장면을 고칠 수 있다.
struct DataFixture {
    DataFixture() noexcept
        : registered(env.Ready() && RegisterAnimationTypes(env.modules).IsOk()),
          scene(env, *env.source), bulk(env.allocator) {
        ready = registered && scene.ready && scene.CreateClip(BasePackageId, 30, 1.0f, base) &&
                StorePlayback(scene.swing, 31, 1.0f) && StorePlayback(scene.recover, 16, 2.0f) &&
                StorePlayback(base, 31, 3.0f);
    }

    bool StorePlayback(const SceneAsset& clip, uint32 samples, float marker) noexcept {
        return StoreMarkerPlayback(env.allocator, bulk, *scene.Clip(clip), samples, marker);
    }

    // swing은 base의 0번 프레임을, recover는 swing을 기준으로 삼는 가산 클립으로 바꾼다.
    bool MakeClipsAdditive() noexcept {
        return scene.MakeAdditive(scene.swing, AdditiveBasePose::Frame, base.object) &&
               scene.MakeAdditive(scene.recover, AdditiveBasePose::Scaled, scene.swing.object);
    }

    bool Load() noexcept {
        const SceneAsset assets[MaxAssets] = {scene.skeleton, base,        scene.swing,
                                              scene.recover,  scene.curve, scene.composition};
        PackageWriteOptions options = asset_test::CookedOptions();
        options.bulkSource = &bulk;
        Array<uint8> files[MaxAssets] = {Array<uint8>(env.allocator), Array<uint8>(env.allocator),
                                         Array<uint8>(env.allocator), Array<uint8>(env.allocator),
                                         Array<uint8>(env.allocator), Array<uint8>(env.allocator)};
        for (usize at = 0; at < MaxAssets; ++at) {
            files[at] = asset_test::Write(env.allocator, *env.source, assets[at].package, options);
            if (files[at].IsEmpty()) {
                return false;
            }
        }

        ObjectHandle handles[MaxAssets];
        ObjectRegistry& target = *env.target;
        if (!asset_test::LoadAll(env, target, files, PackageKind::Cooked, nullptr, roots,
                                 handles)) {
            return false;
        }

        auto skeleton = target.FindObject(target.OwnerAccess(), handles[0], StringView());
        auto composition =
            target.FindObject(target.OwnerAccess(), handles[MaxAssets - 1], StringView());
        if (!skeleton || !composition) {
            return false;
        }

        loadedSkeleton = asset_test::Pointer<Skeleton>(target, skeleton.Value());
        loaded = asset_test::Pointer<AnimationComposition>(target, composition.Value());
        return loadedSkeleton != nullptr && loaded != nullptr;
    }

    Result<void> Read(AnimationCompositionData& out,
                      AnimationCompositionDiagnostic* failure = nullptr) noexcept {
        return ReadAnimationCompositionData(*env.target, env.target->OwnerAccess(), *loaded, out,
                                            failure);
    }

    asset_test::AssetEnv env;
    bool registered = false;
    CompositionScene scene;
    MemoryBulkSource bulk;
    SceneAsset base;
    RootRef<Object> roots[MaxAssets];
    const Skeleton* loadedSkeleton = nullptr;
    const AnimationComposition* loaded = nullptr;
    bool ready = false;
};

// 트랙이 하나인 클립이 marker로 만든 것인지다.
inline bool HasMarker(const SharedAnimationClip& clip, float marker) noexcept {
    return clip.data->playback.tracks.Size() == 1 &&
           clip.data->playback.tracks[0].translation[0].x == marker;
}

inline bool SameSegment(const AnimationCompositionPlacedSegment& segment, uint32 clip, double rate,
                        uint32 loops, double start, double length) noexcept {
    return segment.clip == clip && segment.rate == rate && segment.loopCount == loops &&
           segment.start == start && segment.length == length;
}

// 메시 본이 스켈레톤과 같은 연결을 만든다.
inline bool BuildBones(DataFixture& fixture, PoseSkeleton& out) noexcept {
    Allocator& allocator = fixture.env.allocator;
    SkeletalMesh mesh(allocator);
    PoseSkeletonReport report(allocator);
    return BuildHierarchy(fixture.env.names, HumanBones, mesh.bones) &&
           BuildPoseSkeleton(mesh, *fixture.loadedSkeleton, out, report).IsOk();
}

} // namespace rocks::test::composition_data_fixture
