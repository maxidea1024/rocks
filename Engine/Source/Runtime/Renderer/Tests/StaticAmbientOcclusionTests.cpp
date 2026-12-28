#include <Renderer/StaticAmbientOcclusionGpu.h>
#include <TestSupport/Test.h>

// 구운 조명에 화면 AO를 곱하는 pass를 넣는 조건이다(Docs/Design/Renderer 30.6.8절 RS7e3).
namespace static_ambient_occlusion_tests {
using namespace rocks;

TEST(StaticAmbientOcclusion_NeededOnlyWhenItChangesTheImage) {
    render::RenderView view;
    view.renderPath = render::RenderPath::Deferred;
    const render::IndirectLightingResolution none;
    REQUIRE(render::StaticAmbientOcclusionNeeded(view, true, true, none));

    CHECK(!render::StaticAmbientOcclusionNeeded(view, false, true, none));
    CHECK(!render::StaticAmbientOcclusionNeeded(view, true, false, none));

    // 라이트맵 확산을 대신하는 동적 GI에서는 곱할 구운 조명이 없다. 라이트맵을 그대로 두는 방식은
    // 곱한다.
    render::IndirectLightingResolution dynamicGi;
    dynamicGi.gi = render::DynamicGiMethod::Radia;
    CHECK(!render::StaticAmbientOcclusionNeeded(view, true, true, dynamicGi));
    dynamicGi.gi = render::DynamicGiMethod::VoxelConeTracing;
    CHECK(render::StaticAmbientOcclusionNeeded(view, true, true, dynamicGi));

    render::RenderView unlit = view;
    unlit.lighting = false;
    CHECK(!render::StaticAmbientOcclusionNeeded(unlit, true, true, none));
    render::RenderView zero = view;
    zero.post.ambientOcclusionStaticFraction = 0.0f;
    CHECK(!render::StaticAmbientOcclusionNeeded(zero, true, true, none));
    render::RenderView forward = view;
    forward.renderPath = render::RenderPath::ForwardPlus;
    CHECK(!render::StaticAmbientOcclusionNeeded(forward, true, true, none));
}

} // namespace static_ambient_occlusion_tests
