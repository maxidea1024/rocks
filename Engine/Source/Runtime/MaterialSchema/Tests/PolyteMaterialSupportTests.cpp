#include <Base/InitializerList.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <MaterialSchema/PolyteMaterialSupport.h>
#include <TestSupport/Test.h>

// 머티리얼을 Polyte로 그릴 수 있는가의 시험이다(Docs/Design/Polyte 1.3절 5번).
using namespace rocks;
using namespace rocks::material;

namespace polyte_material_support_tests_file {

using Support = PolyteMaterialSupport;

Support Of(MaterialDomain domain, BlendMode blend, ShadingModel model = ShadingModel::DefaultLit,
           bool isSky = false) noexcept {
    MaterialShaderTraitsFixed traits;
    traits.domain = domain;
    traits.blendMode = blend;
    traits.shadingModels = 1u << static_cast<uint32>(model);
    traits.isSky = isSky;
    return PolyteMaterialSupportOf(traits);
}

TEST(PolyteMaterialSupport_FollowsBlendMode) {
    CHECK(Of(MaterialDomain::Surface, BlendMode::Opaque) == Support::Opaque);
    CHECK(Of(MaterialDomain::Surface, BlendMode::Masked) == Support::Masked);
    for (const BlendMode blend :
         {BlendMode::Translucent, BlendMode::TranslucentColoredTransmittance, BlendMode::Additive,
          BlendMode::Modulate, BlendMode::AlphaComposite, BlendMode::AlphaHoldout}) {
        CHECK(Of(MaterialDomain::Surface, blend) == Support::Unsupported);
    }
}

// 물과 하늘은 자기 pass로 그린다. 다른 모델과 섞인 물은 물 pass가 아니다.
TEST(PolyteMaterialSupport_RejectsOwnPasses) {
    for (const BlendMode blend : {BlendMode::Opaque, BlendMode::Masked}) {
        CHECK(Of(MaterialDomain::Surface, blend, ShadingModel::SingleLayerWater) ==
              Support::Unsupported);
        CHECK(Of(MaterialDomain::Surface, blend, ShadingModel::Unlit, true) ==
              Support::Unsupported);
    }

    MaterialShaderTraitsFixed mixed;
    mixed.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater) |
                          1u << static_cast<uint32>(ShadingModel::DefaultLit);
    CHECK(PolyteMaterialSupportOf(mixed) == Support::Opaque);
}

// 볼륨은 표면이 아니다. 나머지 영역은 렌더러가 불투명 기본 머티리얼로 바꾼다.
TEST(PolyteMaterialSupport_FollowsDomain) {
    CHECK(Of(MaterialDomain::Volume, BlendMode::Opaque) == Support::Unsupported);
    CHECK(Of(MaterialDomain::DeferredDecal, BlendMode::Translucent) == Support::Opaque);
    CHECK(Of(MaterialDomain::PostProcess, BlendMode::Opaque) == Support::Opaque);
}

} // namespace polyte_material_support_tests_file
