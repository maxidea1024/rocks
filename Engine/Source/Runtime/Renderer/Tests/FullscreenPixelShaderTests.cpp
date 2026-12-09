#include "../../RenderBase/Tests/RecordingDevice.h"
#include "../../RenderBase/Tests/RegistryShaderSet.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderBase/UtilityShaderTypes.h>
#include <Renderer/FullscreenPixelShader.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TestSupport/Test.h>

// 전체 화면 PS 여는 도우미 시험이다(Docs/Design/Renderer 31.9절 RS8b1): 표본 수별 고르기(1은 1표본
// 판, 2·4는 열린 표본별 판, 그 밖의 수와 열리지 않은 판은 nullptr)와 집합에 1표본 항목이 없을 때의
// 실패(쿠킹이 오래됨 — FindEntry 오류, 출력은 열리지 않음). 표본별 판을 실제로 여는 경로는 장치마다
// Sandbox self-test(하늘·안개·굴절을 여는 렌더러 Open)가 본다.
using namespace rocks;
namespace fullscreen_pixel_shader_tests_file {

using rocks::render::testing::RecordingDevice;
using rocks::render::testing::RegistryShaderSet;

SystemAllocator& Allocator_() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 자원 지도가 있는(열린) PS 자리를 만든다(빈 표 — 고르기 규칙만 본다).
bool MarkOpen(render::FullscreenPixelShader& shader, uint32 entry) noexcept {
    auto map = render::ShaderResourceMap::Build(
        Allocator_(), Span<const render::ResourceParameter>(),
        Span<const shader::ShaderBindingLayout* const>(), graphics::PipelineBindingNames{});
    if (!map) {
        return false;
    }

    auto owned = UniquePtr<render::ShaderResourceMap>::TryMake(Allocator_(), Move(map.Value()));
    if (!owned) {
        return false;
    }

    shader.entry = entry;
    shader.resourceMap = Move(owned.Value());
    return true;
}

TEST(FullscreenPixelShader_ForPicksTheOpenedSampleCount) {
    render::SampledFullscreenPixelShaders shaders;
    // 아무것도 열리지 않았으면 모든 수가 nullptr다.
    const uint32 counts[] = {0, 1, 2, 3, 4, 8};
    for (const uint32 samples : counts) {
        CHECK(shaders.For(samples) == nullptr);
    }

    // 1표본과 4표본 판만 열린다(2표본은 장치·형식이 막은 경우).
    constexpr uint32 SingleEntry = 7;
    constexpr uint32 FourEntry = 11;
    REQUIRE(MarkOpen(shaders.single, SingleEntry));
    REQUIRE(MarkOpen(shaders.msaa[render::MsaaSampleCountPermutation(4)], FourEntry));
    REQUIRE(shaders.For(1) != nullptr && shaders.For(4) != nullptr);
    CHECK(shaders.For(1)->entry == SingleEntry);
    CHECK(shaders.For(4)->entry == FourEntry);
    CHECK(shaders.For(2) == nullptr);
    CHECK(shaders.For(0) == nullptr);
    CHECK(shaders.For(3) == nullptr);
    CHECK(shaders.For(8) == nullptr);

    // 2표본 판이 열리면 그 판이다(퍼뮤테이션 번호는 MSAA resolve와 같다).
    constexpr uint32 TwoEntry = 13;
    REQUIRE(MarkOpen(shaders.msaa[render::MsaaSampleCountPermutation(2)], TwoEntry));
    REQUIRE(shaders.For(2) != nullptr);
    CHECK(shaders.For(2)->entry == TwoEntry);
    CHECK(shaders.For(4)->entry == FourEntry);
}

TEST(FullscreenPixelShader_MissingEntryFailsWithoutOpening) {
    // 엔진 타입만 담은 집합에는 안개 PS가 없다(렌더러 타입을 쿠킹하지 않은 오래된 집합).
    shader::ShaderTypeRegistry registry(Allocator_());
    REQUIRE(registry.Register(render::EngineShaderTypes()) &&
            registry.RegisterVertexInputTypes(render::EngineVertexInputTypes()) &&
            registry.Freeze());
    RecordingDevice device(Allocator_());
    RegistryShaderSet shaders(Allocator_(), device, registry);
    REQUIRE(shaders.ready);
    auto vertex =
        shaders.set.FindEntry(render::FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    REQUIRE(vertex);
    render::SharedConstantSlotTable slots;
    const render::FullscreenPixelType single{
        render::HeightFogPixelType, shader::ShaderParameterLayoutOf<render::HeightFogParameters>()};
    const render::FullscreenPixelType msaa{
        render::HeightFogMsaaPixelType,
        shader::ShaderParameterLayoutOf<render::HeightFogMsaaParameters>()};
    render::SampledFullscreenPixelShaders out;
    auto opened = render::OpenSampledFullscreenPixelShaders(
        Allocator_(), shaders.set, slots, vertex.Value(), single, msaa, "height fog", out);
    REQUIRE(!opened);
    CHECK(opened.Error() == ErrorCode::NotFound);
    CHECK(!out.single.IsOpen());
    CHECK(out.For(1) == nullptr && out.For(4) == nullptr);
}

} // namespace fullscreen_pixel_shader_tests_file
