#pragma once

#include "../../../Runtime/WorldIntegration/Tests/SkinnedMeshTestSupport.h"
#include "../../EditorViewport/Tests/PreviewTestConfig.h"
#include "../../EditorViewport/Tests/PreviewTestHost.h"
#include "AnimationPreviewMeshTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <EditorViewport/PreviewSceneSettings.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// 창의 미리 보기 시험이 함께 쓰는 셸 서비스와 로드한 메시다(Docs/Design/AnimationBlend 10.10절).
// 미리 보기 World에는 에셋을 읽는 것이 없다. 그래서 넣은 에셋은 바로 "로드 실패"이고, 시험이 로드가
// 끝난 것을 흉내 낸다.
namespace rocks::editor::animation_preview_services_test_support {

using namespace animation_preview_mesh_test_support;
namespace mesh_fixture = rocks::test::skinned_mesh_component_tests_file;

// 재생을 잴 때의 한 프레임(초)이다. 이진수로 딱 떨어진다.
inline constexpr double PlayFrame = 1.0 / 32.0;
// 시험 클립에서 arm이 1초에 움직이는 거리와 시작 자리(cm)다.
inline constexpr double ArmSpeed = 30.0;
inline constexpr double ArmStart = 10.0;
inline constexpr usize ArmBone = 1;

inline bool IsNear(double value, double expected) noexcept {
    constexpr double Tolerance = 1.0e-3;
    return math::Abs(value - expected) <= Tolerance;
}

// 빈 설정 화면을 만드는 viewport 모듈 대역이다.
struct PreviewModule final : EditorViewportModuleApi {
    explicit PreviewModule(Allocator& memory) noexcept : allocator(memory) {
    }

    Result<SharedPtr<PreviewSceneSettings>>
    MakePreviewSceneSettings(PreviewSceneSettingsArgs args) noexcept override {
        scene = args.scene.IsBound() ? args.scene.Execute() : nullptr;
        return SharedPtr<PreviewSceneSettings>::TryMake(allocator, allocator, args.shaper,
                                                        ui::Platform{});
    }

    Result<void> StorePreviewRig(config::ConfigContext&, const PreviewRigState&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SelectPreviewProfile(config::ConfigContext&, usize) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Allocator& allocator;
    // 설정 탭이 받은 장면이다.
    EditorPreviewScene* scene = nullptr;
};

// 창보다 먼저 만들고 늦게 부순다.
struct PreviewServices {
    bool HasServices() const noexcept {
        return host.registered && config.ready && meshes.ready;
    }

    // 장면의 프레임 하나다.
    void RunScenes(double seconds) noexcept {
        for (PreviewWorldFrameClient* const client : host.clients) {
            client->UpdateFrame(seconds);
        }
    }

    // LOD가 둘인 로드한 메시다. postProcess는 메시에 적힌 후처리 그래프다. 실패하면 null이다.
    SharedPtr<const SkinnedMeshShared> MakeLoadedMesh(AssetId postProcess = {},
                                                      uint32 lodCount = 2) noexcept {
        auto shared = meshes.ReadWithLods(host.allocator, lodCount, 0, FixedId(SkeletonId));
        if (shared) {
            // 방금 만든 사본이라 아직 아무도 읽지 않는다. 시험 메시의 최소 LOD는 1이다.
            SkinnedMeshShared& data = const_cast<SkinnedMeshShared&>(*shared);
            data.meshMinLod = 0;
            data.postProcessGraph = postProcess;
        }

        return shared;
    }

    editor_viewport_test::PreviewHost host;
    editor_viewport_test::PreviewConfig config{host.allocator, host.types};
    mesh_fixture::SkinnedAssets meshes{host};
    PreviewModule viewports{host.allocator};
};

} // namespace rocks::editor::animation_preview_services_test_support
