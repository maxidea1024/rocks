#include "RendererTestMaterials.h"

#include "../../../../Shaders/Shared/AlphaHoldoutDefinitions.h"
#include "../../../../Shaders/Shared/SubsurfaceProfileLayout.h"

#include <Core/Memory/SystemAllocator.h>
#include <Renderer/AlphaHoldout.h>
#include <Renderer/Renderer.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// primitive alpha holdout(Docs/Design/Renderer 46.5절 HO2)의 판정과 View 표지 시험이다.
using namespace rocks;

namespace alpha_holdout_tests_file {

constexpr uint32 FrameSlots = 2;

// 판정은 지원·전파·view 허용이 모두 참이고 capture view가 아닐 때만 참이다(16 조합 — UE
// IsPrimitiveAlphaHoldoutEnabled). holdout bit는 HLSL 정의와 같고 subsurface bit와 겹치지 않는다.
TEST(AlphaHoldout_EnabledNeedsSupportPropagateAllowAndNoCapture) {
    for (uint32 mask = 0; mask < 16; ++mask) {
        const bool support = (mask & 1u) != 0;
        const bool propagate = (mask & 2u) != 0;
        const bool allowed = (mask & 4u) != 0;
        const bool capture = (mask & 8u) != 0;
        CHECK(render::PrimitiveAlphaHoldoutEnabled(support, propagate, allowed, capture) ==
              (mask == 7u));
    }

    static_assert(render::ViewFlagPrimitiveAlphaHoldout == VIEW_FLAG_PRIMITIVE_ALPHA_HOLDOUT);
    static_assert(render::MeshDrawFlagAlphaHoldout == MESH_DRAW_FLAG_ALPHA_HOLDOUT);
    CHECK((render::ViewFlagPrimitiveAlphaHoldout &
           (render::SubsurfaceViewDualSpecular | render::SubsurfaceViewScattering)) == 0u);
    CHECK((render::MeshDrawFlagAlphaHoldout &
           (render::MeshDrawFlagReceivesDecals | render::MeshDrawFlagCastContactShadow)) == 0u);
}

// Renderer가 View 상수에 holdout bit를 싣는다(AddViewResult): 지원 켠 렌더러에서는 전파를 켜고
// 허용한 view(Forward+·Deferred)만 켜진다. 허용 끈 view, 전파 끈 view, 지원 끈 렌더러는 꺼진다.
// Deferred view의 subsurface bit(SubsurfaceViewDualSpecular)는 그대로다.
TEST(AlphaHoldout_RendererSetsViewFlag) {
    constexpr uint32 ViewCount = 4;
    render::ViewDesc views[ViewCount];
    for (uint32 index = 0; index < ViewCount; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].renderSize = IntVec2(64, 64);
        views[index].bufferSize = IntVec2(64, 64);
        views[index].post.propagateAlpha = true;
    }

    views[1].renderPath = render::RenderPath::Deferred;
    views[2].allowPrimitiveAlphaHoldout = false;
    views[3].post.propagateAlpha = false;
    const bool supportModes[] = {true, false};
    for (const bool support : supportModes) {
        SystemAllocator allocator;
        WorkerScheduler scheduler(allocator);
        render::RendererDesc desc{&scheduler, FrameSlots};
        desc.supportPrimitiveAlphaHoldout = support;
        render::Renderer renderer(allocator, desc);
        renderer_test::TestMaterialContext context;
        renderer.SetMaterialContext(&context.context);
        render::RendererFramePacket packet;
        packet.scene = render::RenderSceneId{3, 1, 0};
        packet.views = views;
        REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
        REQUIRE(renderer.Views().Size() == ViewCount);
        const auto holdout = [&](uint32 index) noexcept {
            return (renderer.Views()[index].constants.viewFlags &
                    render::ViewFlagPrimitiveAlphaHoldout) != 0u;
        };
        CHECK(holdout(0) == support);
        CHECK(holdout(1) == support);
        CHECK(!holdout(2));
        CHECK(!holdout(3));
        CHECK((renderer.Views()[1].constants.viewFlags & render::SubsurfaceViewDualSpecular) !=
              0u);
    }
}

} // namespace alpha_holdout_tests_file
