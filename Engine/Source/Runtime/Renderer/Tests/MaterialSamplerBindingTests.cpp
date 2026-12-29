#include "../../RenderGraph/Tests/GraphTestSupport.h"
#include "../Private/RendererMaterialDraw.h"

#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <TestSupport/Test.h>

// 머티리얼을 묶을 때 앞 그리기의 샘플러가 남지 않는지 본다(Docs/Design/Renderer 30.6.4절). 장치는
// 준 샘플러를 다음 그리기에도 쓰므로, 라이트맵의 clamp가 반복하는 머티리얼 텍스처에 걸릴 수 있다.
using namespace rocks;
namespace material_sampler_binding_tests_file {

using graphics::AddressMode;
using graphics::ShaderStage;
using render::NoMaterialBindingSlot;
using render::testing::GraphBench;

TraceScopeName DrawName("MaterialSamplerBindingTests.Draw");

TEST(MaterialSamplerBinding_ClearsTheSamplersOfTheDrawBefore) {
    // 앞 그리기의 라이트맵 샘플러 자리가 다음 머티리얼의 텍스처 샘플러 자리다.
    constexpr uint32 SharedSlot = 3;
    constexpr uint32 VertexSlot = 1;
    constexpr uint32 LightmapSlot = 6;
    // 텍스처 slot 0은 픽셀만, slot 1은 정점만 읽는다.
    const uint32 samplerSlots[] = {NoMaterialBindingSlot, SharedSlot, VertexSlot,
                                   NoMaterialBindingSlot};
    static_assert(sizeof(samplerSlots) / sizeof(samplerSlots[0]) == 2 * render::MaterialStageCount);

    render::MaterialDraw before;
    for (uint32 stage = 0; stage < render::MaterialStageCount; ++stage) {
        before.constantSlots[stage] = NoMaterialBindingSlot;
        before.sharedWrapSlots[stage] = NoMaterialBindingSlot;
        before.sharedClampSlots[stage] = NoMaterialBindingSlot;
    }

    render::MaterialDraw after = before;
    before.staticLightingSlots.samplers[0] = SharedSlot;
    after.staticLightingSlots.samplers[0] = LightmapSlot;
    after.textureSamplerSlots = Span<const uint32>(samplerSlots);

    GraphBench bench;
    render::RenderGraph graph(bench.Next());
    bool isBound = false;
    bool wasClamped = false;
    render::GraphPassAccesses accesses(graph);
    REQUIRE(graph.AddPass(
        DrawName, render::GraphPassKind::Compute, render::GraphPassFlags::HasSideEffects, accesses,
        [&](render::GraphPassContext& pass) noexcept {
            graphics::SamplerDesc clamp;
            clamp.addressU = AddressMode::Clamp;
            const bool isGiven =
                pass.Commands().SetSampler(ShaderStage::Vertex, VertexSlot, &clamp).IsOk() &&
                render::BindMaterial(pass, before);
            wasClamped = bench.device.SamplerDescAt(ShaderStage::Pixel, SharedSlot).addressU ==
                             AddressMode::Clamp &&
                         bench.device.SamplerDescAt(ShaderStage::Vertex, VertexSlot).addressU ==
                             AddressMode::Clamp;
            isBound = isGiven && render::BindMaterial(pass, after);
        }));
    REQUIRE(graph.Execute());
    REQUIRE(isBound);
    CHECK(wasClamped);
    // 값이 지워진 자리는 기본 desc로 읽힌다. 실제 장치는 짝 텍스처의 샘플러를 쓴다.
    CHECK(bench.device.SamplerDescAt(ShaderStage::Pixel, SharedSlot).addressU == AddressMode::Wrap);
    CHECK(bench.device.SamplerDescAt(ShaderStage::Vertex, VertexSlot).addressU ==
          AddressMode::Wrap);
    CHECK(bench.device.SamplerDescAt(ShaderStage::Pixel, LightmapSlot).addressU ==
          AddressMode::Clamp);
}

} // namespace material_sampler_binding_tests_file
