#include <Graphics/DeviceTypes.h>
#include <Graphics/PipelineState.h>
#include <Renderer/RendererGpu.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <TestSupport/Test.h>

// GBuffer D 그리기 규칙 시험이다(Docs/Design/Renderer 32.3절 RS9a1): 거부 원인(형식에 GBuffer pass
// 없음 → 타깃별 mask 없음 → D 없는 pass의 D PS 순서)과 base pass 파이프라인 색 타깃(수·형식·D 쓰기
// mask)이다. self-test 장치는 모두 independentBlend가 있어 그 거부는 여기서만 실행된다.
using namespace rocks;

namespace gbuffer_draw_rules_tests_file {

// 원인은 앞선 것 하나다: GBuffer pass가 없으면 다른 조건과 무관하게 NoPass, D를 쓰지 않는 PS는 늘
// 그린다(D 유무·장치 기능 무관), D를 쓰는 PS는 타깃별 mask가 없으면 NoIndependentBlend, D 없는
// pass면 MissingTarget이다.
TEST(RendererGBuffer_DrawFailureCauses) {
    for (uint32 bits = 0; bits < 8; ++bits) {
        const bool writesD = (bits & 1u) != 0;
        const bool passHasD = (bits & 2u) != 0;
        const bool independentBlend = (bits & 4u) != 0;
        CHECK(render::GBufferDrawFailureOf(true, writesD, passHasD, independentBlend) ==
              render::GBufferDrawFailureNoPass);
        const uint8 failure =
            render::GBufferDrawFailureOf(false, writesD, passHasD, independentBlend);
        const uint8 expected = !writesD            ? uint8{0}
                               : !independentBlend ? render::GBufferDrawFailureNoIndependentBlend
                               : !passHasD         ? render::GBufferDrawFailureMissingTarget
                                                   : uint8{0};
        CHECK(failure == expected);
    }

    // 원인 bit는 서로 겹치지 않는다(원인마다 Error 한 번 — MaterialGpu::gbufferFailuresReported).
    CHECK((render::GBufferDrawFailureNoPass & render::GBufferDrawFailureNoIndependentBlend) == 0);
    CHECK((render::GBufferDrawFailureNoPass & render::GBufferDrawFailureMissingTarget) == 0);
    CHECK((render::GBufferDrawFailureNoIndependentBlend &
           render::GBufferDrawFailureMissingTarget) == 0);
}

// Forward+는 장면 색 하나, Deferred는 넷(A·B·C), D가 붙으면 다섯이고 D 쓰기 mask는 PS가 D를 쓸
// 때만 켜진다. 같은 pass의 D 쓰는 PS·안 쓰는 PS 파이프라인은 mask로만 갈린다.
TEST(RendererGBuffer_BasePassColorTargets) {
    graphics::PipelineDesc forward;
    render::SetBasePassColorTargets(forward, false, false, false);
    CHECK(forward.colorTargetCount == 1);
    CHECK(forward.colorFormats[0] == render::RendererSceneColorFormat);

    graphics::PipelineDesc deferred;
    render::SetBasePassColorTargets(deferred, true, false, true);
    CHECK(deferred.colorTargetCount == 4);
    CHECK(deferred.colorFormats[0] == render::RendererSceneColorFormat);
    CHECK(deferred.colorFormats[1] == render::RendererGBufferAFormat);
    CHECK(deferred.colorFormats[2] == render::RendererGBufferBFormat);
    CHECK(deferred.colorFormats[3] == render::RendererGBufferCFormat);
    CHECK(deferred.blend[render::RendererGBufferDTarget].writeMask ==
          graphics::ColorWriteMask::All);

    graphics::PipelineDesc writes;
    render::SetBasePassColorTargets(writes, true, true, true);
    CHECK(writes.colorTargetCount == render::GBufferPassTargetsWithCustomData);
    CHECK(writes.colorFormats[render::RendererGBufferDTarget] == render::RendererGBufferDFormat);
    CHECK(writes.blend[render::RendererGBufferDTarget].writeMask == graphics::ColorWriteMask::All);

    graphics::PipelineDesc keeps;
    render::SetBasePassColorTargets(keeps, true, true, false);
    CHECK(keeps.colorTargetCount == render::GBufferPassTargetsWithCustomData);
    CHECK(keeps.colorFormats[render::RendererGBufferDTarget] == render::RendererGBufferDFormat);
    CHECK(keeps.blend[render::RendererGBufferDTarget].writeMask == graphics::ColorWriteMask::None);
    for (uint32 target = 0; target < render::RendererGBufferDTarget; ++target) {
        CHECK(keeps.colorFormats[target] == writes.colorFormats[target]);
        CHECK(keeps.blend[target].writeMask == writes.blend[target].writeMask);
    }
}

} // namespace gbuffer_draw_rules_tests_file
