#include <Base/InitializerList.h>
#include <Graphics/DeviceTypes.h>
#include <Graphics/PipelineState.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/LayeredSurfaceTargets.h>
#include <Renderer/RendererGpu.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <TestSupport/Test.h>

// 다층 표면 저장(Docs/Design/LayeredSurface 8.4·8.6절)의 장치 없는 규칙 시험이다: 저장 방식 고르기,
// 화소당 단어 수와 배열 장 수, 저장 이미지에 쓰는 모델, base pass 색 타깃이다.
using namespace rocks;

namespace layered_surface_targets_tests_file {

uint32 Bit(ShadingModel model) noexcept {
    return 1u << static_cast<uint32>(model);
}

TEST(LayeredSurface_StorageSelection) {
    using render::DeferredStorage;
    using render::SelectDeferredStorage;
    const uint32 forward = shader::ShaderRenderPathForwardPlus;
    const uint32 gbuffer = forward | shader::ShaderRenderPathDeferred;
    const uint32 layered = forward | shader::ShaderRenderPathDeferredLayered;
    const uint32 both = gbuffer | layered;
    for (uint32 bits = 0; bits < 4; ++bits) {
        const bool pixelStores = (bits & 1u) != 0;
        const bool prefer = (bits & 2u) != 0;
        // Deferred 경로가 없으면 고를 것이 없고, GBuffer만 쿠킹했으면 설정과 무관하게 GBuffer다.
        CHECK(SelectDeferredStorage(forward, pixelStores, prefer) == DeferredStorage::None);
        CHECK(SelectDeferredStorage(gbuffer, pixelStores, prefer) == DeferredStorage::GBuffer);
        // 다층 저장만 쿠킹했으면 설정이 꺼져 있어도 쓰고, 장치가 PS 저장 이미지를 못 쓰면 없다.
        CHECK(SelectDeferredStorage(layered, pixelStores, prefer) ==
              (pixelStores ? DeferredStorage::LayeredSurface : DeferredStorage::None));
        CHECK(SelectDeferredStorage(both, pixelStores, prefer) ==
              (pixelStores && prefer ? DeferredStorage::LayeredSurface : DeferredStorage::GBuffer));
    }
}

TEST(LayeredSurface_WordsAndSlices) {
    // Cloth만 네 단어다. 빈 집합(그리는 머티리얼 없음)도 렌더 타깃 세 장은 있다.
    CHECK(render::LayeredSurfaceWords(0) == 3);
    CHECK(render::LayeredSurfaceWords(Bit(ShadingModel::DefaultLit)) == 3);
    CHECK(render::LayeredSurfaceWords(Bit(ShadingModel::Eye)) == 3);
    CHECK(render::LayeredSurfaceWords(Bit(ShadingModel::Cloth)) == 4);
    CHECK(render::LayeredSurfaceWords(Bit(ShadingModel::DefaultLit) | Bit(ShadingModel::Cloth)) ==
          4);
    // 단어 0–2, 산란 데이터 두 장, 단어 3부터다.
    CHECK(render::LayeredSurfaceSlices(0, false) == 5);
    CHECK(render::LayeredSurfaceSlices(3, false) == 5);
    CHECK(render::LayeredSurfaceSlices(4, false) == 6);
    CHECK(render::LayeredSurfaceSlices(20, false) == 22);
    // 정적 그림자 채널의 장은 늘 끝에 하나 더 있다.
    CHECK(render::LayeredSurfaceSlices(0, true) == 6);
    CHECK(render::LayeredSurfaceSlices(3, true) == 6);
    CHECK(render::LayeredSurfaceSlices(20, true) == 23);
}

TEST(LayeredSurface_StorageWriters) {
    for (uint32 model = 0; model <= static_cast<uint32>(ShadingModel::ThinTranslucent); ++model) {
        const bool writes = model == static_cast<uint32>(ShadingModel::Cloth) ||
                            model == static_cast<uint32>(ShadingModel::Eye);
        CHECK(render::WritesLayeredStorage(1u << model) == writes);
    }

    CHECK(!render::WritesLayeredStorage(0));
    CHECK(render::WritesLayeredStorage(Bit(ShadingModel::DefaultLit) | Bit(ShadingModel::Eye)));
}

TEST(LayeredSurface_MaterialUse) {
    // closure를 내지 않은 머티리얼은 shading model이 정한다.
    material::MaterialSurfaceLayout surface;
    surface.uintPerPixel = 20;
    const render::LayeredMaterialUse classic =
        render::GetLayeredMaterialUse(Bit(ShadingModel::Cloth), surface);
    CHECK(classic.shadingModels == Bit(ShadingModel::Cloth));
    CHECK(classic.words == 4);
    CHECK(classic.writesStorage);
    CHECK(!classic.closures);
    CHECK(classic.closureCount == 1);

    // 낸 머티리얼은 번역기가 센 단어 수와 해독 모델 집합이다.
    surface.layeredShadingModels = Bit(ShadingModel::DefaultLit) | Bit(ShadingModel::ClearCoat);
    surface.closureCount = 3;
    const render::LayeredMaterialUse layered =
        render::GetLayeredMaterialUse(Bit(ShadingModel::Cloth), surface);
    CHECK(layered.shadingModels == surface.layeredShadingModels);
    CHECK(layered.words == 20);
    CHECK(layered.writesStorage);
    CHECK(layered.closures);
    CHECK(layered.closureCount == 3);

    // 두 단어(단순)여도 렌더 타깃 세 장이고 저장 이미지에는 쓰지 않는다.
    surface.uintPerPixel = 2;
    const render::LayeredMaterialUse simple =
        render::GetLayeredMaterialUse(Bit(ShadingModel::DefaultLit), surface);
    CHECK(simple.words == 3);
    CHECK(!simple.writesStorage);
    CHECK(simple.closures);
}

TEST(LayeredSurface_BasePassColorTargets) {
    using graphics::ColorWriteMask;
    graphics::PipelineDesc state;
    render::SetLayeredBasePassColorTargets(state, false, false);
    CHECK(state.colorTargetCount == render::LayeredBasePassTargets);
    CHECK(state.colorFormats[0] == render::RendererSceneColorFormat);
    for (uint32 target = 1; target < render::LayeredBasePassTargets; ++target) {
        CHECK(state.colorFormats[target] == render::LayeredSurfaceFormat);
        CHECK(state.blend[target].writeMask == ColorWriteMask::All);
    }

    // 정적 그림자 장이 붙은 view에서는 그 장을 쓰지 않는 파이프라인도 타깃 여섯이고 쓰기 mask만
    // 끈다.
    for (const bool written : {false, true}) {
        graphics::PipelineDesc attached;
        render::SetLayeredBasePassColorTargets(attached, true, written);
        CHECK(attached.colorTargetCount == render::LayeredBasePassTargetsWithStaticShadow);
        CHECK(attached.colorFormats[render::LayeredStaticShadowTarget] ==
              render::LayeredSurfaceFormat);
        CHECK(attached.blend[render::LayeredStaticShadowTarget].writeMask ==
              (written ? ColorWriteMask::All : ColorWriteMask::None));
        CHECK(attached.blend[render::LayeredStaticShadowTarget - 1].writeMask ==
              ColorWriteMask::All);
    }
}

} // namespace layered_surface_targets_tests_file
