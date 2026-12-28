#include <Base/InitializerList.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromAttributesProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromAttributesProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.h>

#include "MaterialGraphFixture.h"
#include "MaterialIrEvaluator.h"

// UI 영역의 고전 preset 시험이다(Docs/Design/MaterialSystem 6장 Surface "UI 영역의 고전 preset",
// 개정 206): 표면을 잇는 길마다 emissive와 opacity를 넣고 번역한 emissive 값을 계산해 본다.
// Additive만 saturate(opacity)를 곱하고, 다른 블렌드와 Surface 영역은 곱하지 않는다.
using namespace rocks;
using namespace rocks::material;
namespace material_user_interface_surface_tests_file {

using namespace material_graph_fixture;
using namespace material_ir_evaluator;

namespace {

constexpr float UiSurfaceEmissive = 0.5f;
constexpr float UiSurfaceTolerance = 1e-5f;

// 고전 값이 결과 노드까지 가는 길이다.
enum class UiSurfaceRoute : uint8 {
    UnlitPreset,
    DefaultLitPreset,
    SurfaceFromAttributes,
    OutputAttributes,
    OutputPins,
};

constexpr UiSurfaceRoute UiSurfaceRoutes[] = {
    UiSurfaceRoute::UnlitPreset, UiSurfaceRoute::DefaultLitPreset,
    UiSurfaceRoute::SurfaceFromAttributes, UiSurfaceRoute::OutputAttributes,
    UiSurfaceRoute::OutputPins};

// 길 하나에 emissive와 opacity를 잇는다.
void ConnectUiSurface(GraphFixture& fixture, UiSurfaceRoute route, float opacity) noexcept {
    const Guid color = AddConstant(fixture, UiSurfaceEmissive);
    const Guid alpha = AddConstant(fixture, opacity);
    if (route == UiSurfaceRoute::OutputPins) {
        fixture.Connect(color, "Result", OutputNodeId, "EmissiveColor");
        fixture.Connect(alpha, "Result", OutputNodeId, "Opacity");
        return;
    }

    if (route == UiSurfaceRoute::UnlitPreset || route == UiSurfaceRoute::DefaultLitPreset) {
        SurfaceFromShadingModelProperties properties;
        properties.shadingModelOverride = route == UiSurfaceRoute::UnlitPreset
                                              ? ShadingModelPreset::Unlit
                                              : ShadingModelPreset::DefaultLit;
        const Guid preset =
            fixture.Add("Material.SurfaceFromShadingModel", fixture.env.Save(properties));
        fixture.Connect(color, "Result", preset, "EmissiveColor");
        fixture.Connect(alpha, "Result", preset, "Opacity");
        fixture.Connect(preset, "Result", OutputNodeId, "Surface");
        return;
    }

    const Guid make = fixture.Add("Material.MakeAttributes");
    fixture.Connect(color, "Result", make, "EmissiveColor");
    fixture.Connect(alpha, "Result", make, "Opacity");
    if (route == UiSurfaceRoute::OutputAttributes) {
        fixture.Connect(make, "Result", OutputNodeId, "Attributes");
        return;
    }

    const SurfaceFromAttributesProperties properties;
    const Guid surface =
        fixture.Add("Material.SurfaceFromAttributes", fixture.env.Save(properties));
    fixture.Connect(make, "Result", surface, "MaterialAttributes");
    fixture.Connect(surface, "Result", OutputNodeId, "Surface");
}

// 번역한 표면 emissive가 세 성분 모두 expected인가.
bool UiSurfaceEmits(TranslatorEnv& env, UiSurfaceRoute route, MaterialTraitsDesc traits,
                    float opacity, float expected) noexcept {
    GraphFixture fixture(env);
    ConnectUiSurface(fixture, route, opacity);
    traits.useMaterialAttributes = route == UiSurfaceRoute::OutputAttributes;
    MaterialTranslation out(env.allocator);
    if (!fixture.ready || !Translate(fixture, traits, out) || !out.succeeded) {
        return false;
    }

    for (const IrResult& item : out.module.Results()) {
        if (item.entry != IrEntry::Surface || item.slot != StringView("Emissive")) {
            continue;
        }

        EvaluatedIr value;
        if (!EvaluateIr(out, item.value, value) || value.count != 3) {
            return false;
        }

        for (uint8 index = 0; index < value.count; ++index) {
            const float difference = value.values[index] - expected;
            if (difference > UiSurfaceTolerance || difference < -UiSurfaceTolerance) {
                return false;
            }
        }

        return true;
    }

    return false;
}

} // namespace

// Additive는 어느 길이든 emissive × saturate(opacity)다. opacity는 0..1로 자른 뒤 곱한다.
TEST(MaterialUserInterfaceSurface_AdditiveScalesEmissive) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const MaterialTraitsDesc traits = Traits(BlendMode::Additive, MaterialDomain::UserInterface);
    for (const UiSurfaceRoute route : UiSurfaceRoutes) {
        CHECK(UiSurfaceEmits(env, route, traits, 0.25f, UiSurfaceEmissive * 0.25f));
        CHECK(UiSurfaceEmits(env, route, traits, 1.5f, UiSurfaceEmissive));
        CHECK(UiSurfaceEmits(env, route, traits, -1.0f, 0.0f));
    }
}

// 다른 블렌드는 UI pass가 opacity를 알파로 쓰므로 emissive를 바꾸지 않는다.
TEST(MaterialUserInterfaceSurface_OtherBlendsKeepEmissive) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (const BlendMode blend : {BlendMode::Translucent, BlendMode::AlphaComposite}) {
        const MaterialTraitsDesc traits = Traits(blend, MaterialDomain::UserInterface);
        for (const UiSurfaceRoute route : UiSurfaceRoutes) {
            CHECK(UiSurfaceEmits(env, route, traits, 0.25f, UiSurfaceEmissive));
        }
    }
}

// Surface 영역의 Additive는 pass가 opacity를 곱하므로 번역에서 곱하지 않는다(두 번 곱하지 않는다).
TEST(MaterialUserInterfaceSurface_SurfaceDomainKeepsEmissive) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const MaterialTraitsDesc traits = Traits(BlendMode::Additive, MaterialDomain::Surface);
    for (const UiSurfaceRoute route : UiSurfaceRoutes) {
        CHECK(UiSurfaceEmits(env, route, traits, 0.25f, UiSurfaceEmissive));
    }
}

} // namespace material_user_interface_surface_tests_file
