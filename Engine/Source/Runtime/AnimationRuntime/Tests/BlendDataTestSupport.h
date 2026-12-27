#pragma once

#include "CompositionDataTestSupport.h"

#include <Animation/Tests/BlendTestSupport.h>
#include <AnimationRuntime/Blend/AnimationBlendData.h>

// 쿠킹 패키지에서 애니메이션 블렌드의 재생 자료를 읽는 시험이 함께 쓰는
// 장면이다(Docs/Design/AnimationBlend 3.3절).
namespace rocks::test::blend_data_fixture {

using namespace rocks::blend_test;
using composition_data_fixture::HasMarker;
using composition_data_fixture::StoreMarkerPlayback;

// AnimationBlendData::clips의 번호다. Base는 가산 시험에서 뒤에 붙는 기준 클립이다.
inline constexpr uint32 Swing = 0;
inline constexpr uint32 Recover = 1;
inline constexpr uint32 Base = 2;
inline constexpr usize BlendAssetCount = 5;

// 에디터 Registry의 블렌드 장면을 쿠킹 패키지로 쓰고 다른 Registry에 로드한다. 로드하기 전에 장면을
// 고칠 수 있다.
struct BlendDataFixture {
    BlendDataFixture() noexcept
        : registered(env.Ready() && RegisterAnimationTypes(env.modules).IsOk()),
          scene(env, *env.source), bulk(env.allocator) {
        ready = registered && scene.ready && scene.CreateClip(BasePackageId, 30, 1.0f, base) &&
                StoreMarkerPlayback(env.allocator, bulk, *scene.Clip(scene.swing), 31, 1.0f) &&
                StoreMarkerPlayback(env.allocator, bulk, *scene.Clip(scene.recover), 16, 2.0f) &&
                StoreMarkerPlayback(env.allocator, bulk, *scene.Clip(base), 31, 3.0f);
    }

    bool Load() noexcept {
        const SceneAsset assets[BlendAssetCount] = {scene.skeleton, base, scene.swing,
                                                    scene.recover, scene.blend};
        PackageWriteOptions options = asset_test::CookedOptions();
        options.bulkSource = &bulk;
        Array<uint8> files[BlendAssetCount] = {
            Array<uint8>(env.allocator), Array<uint8>(env.allocator), Array<uint8>(env.allocator),
            Array<uint8>(env.allocator), Array<uint8>(env.allocator)};
        for (usize at = 0; at < BlendAssetCount; ++at) {
            files[at] = asset_test::Write(env.allocator, *env.source, assets[at].package, options);
            if (files[at].IsEmpty()) {
                return false;
            }
        }

        ObjectHandle handles[BlendAssetCount];
        ObjectRegistry& target = *env.target;
        if (!asset_test::LoadAll(env, target, files, PackageKind::Cooked, nullptr, roots,
                                 handles)) {
            return false;
        }

        auto found =
            target.FindObject(target.OwnerAccess(), handles[BlendAssetCount - 1], StringView());
        loaded = found ? asset_test::Pointer<AnimationBlend>(target, found.Value()) : nullptr;
        return loaded != nullptr;
    }

    Result<void> Read(AnimationBlendData& out,
                      AnimationBlendDiagnostic* failure = nullptr) noexcept {
        return ReadAnimationBlendData(*env.target, env.target->OwnerAccess(), *loaded, out,
                                      failure);
    }

    asset_test::AssetEnv env;
    bool registered = false;
    BlendScene scene;
    MemoryBulkSource bulk;
    SceneAsset base;
    RootRef<Object> roots[BlendAssetCount];
    const AnimationBlend* loaded = nullptr;
    bool ready = false;
};

} // namespace rocks::test::blend_data_fixture
