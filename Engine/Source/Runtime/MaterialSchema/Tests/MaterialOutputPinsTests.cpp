#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialGraphSchema.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>

// 결과 노드 핀 공개 테이블·판정 함수 시험이다(Docs/Design/MaterialSystem 5.6.1절 MS11): 테이블이
// 노드 정의와 같고, 보이는 핀·활성 핀·표시 이름이 UE IsVisiblePin·IsPropertyActive_Internal·
// GetAttributeOverrideForMaterial 갈래마다 같은 값이다(기대 테이블은 UE 함수 갈래에서 옮겼다).
using namespace rocks;
using namespace rocks::material;
namespace material_output_pins_tests_file {

namespace {

using P = MaterialOutputPin;
using M = ShadingModelPreset;

struct PinsEnv {
    PinsEnv() noexcept
        : names(allocator), namesReady(static_cast<bool>(names.Initialize())),
          registry(allocator, names), catalog(allocator),
          material(MaterialGraphKind::Material, catalog, names, allocator) {
        ready =
            namesReady && registry.Initialize() && material.Ready() &&
            registry.RegisterSchema(material, ModuleLease()) &&
            catalog.RegisterGroups(registry, material, BuiltinMaterialNodeGroups(), ModuleLease());
    }

    SystemAllocator allocator;
    NamePool names;
    bool namesReady = false;
    nodegraph::NodeTypeRegistry registry;
    MaterialNodeCatalog catalog;
    MaterialGraphSchema material;
    bool ready = false;
};

MaterialShadingModelSet Models(Span<const M> models) noexcept {
    MaterialShadingModelSet set;
    for (M model : models) {
        set.Add(model);
    }

    return set;
}

MaterialShadingModelSet One(M model) noexcept {
    return MaterialShadingModelSet::Of(model);
}

MaterialTraitsDesc TraitsOf(MaterialDomain domain, BlendMode blend) noexcept {
    MaterialTraitsDesc traits;
    traits.domain = domain;
    traits.blendMode = blend;
    return traits;
}

bool Active(P pin, const MaterialTraitsDesc& traits, bool surface,
            MaterialShadingModelSet models) noexcept {
    return IsMaterialOutputPinActive(pin, MaterialOutputPinState{traits, surface, models});
}

bool Visible(P pin, const MaterialTraitsDesc& traits, bool surface) noexcept {
    return IsMaterialOutputPinVisible(pin,
                                      MaterialOutputPinState{traits, surface, One(M::DefaultLit)});
}

StringView Label(P pin, const MaterialTraitsDesc& traits, bool surface,
                 MaterialShadingModelSet models, MaterialOutputPinLabel& storage) noexcept {
    storage = MaterialOutputPinDisplayName(pin, MaterialOutputPinState{traits, surface, models});
    return storage.View();
}

} // namespace

// 테이블은 Material.Output 정의와 같은 순서·키·표시 이름이고, 값 상자는 HideValue와 맞다.
TEST(MaterialOutputPins_TableMatchesOutputNode) {
    PinsEnv env;
    REQUIRE(env.ready);
    auto outputName = env.names.TryIntern(MaterialOutputNodeTypeName);
    REQUIRE(outputName);
    const MaterialNodeDefinition* output = env.catalog.Find(outputName.Value());
    REQUIRE(output != nullptr);
    const Span<const MaterialOutputPinInfo> pins = MaterialOutputPins();
    REQUIRE(pins.Size() == MaterialOutputPinCount);
    REQUIRE(output->pins.Size() == MaterialOutputPinCount);
    for (usize index = 0; index < pins.Size(); ++index) {
        const MaterialOutputPinInfo& info = pins[index];
        const MaterialPinDefinition& pin = output->pins[index];
        CHECK(static_cast<usize>(info.pin) == index);
        CHECK(info.key == pin.key);
        CHECK(info.displayName == pin.displayName);
        CHECK(!info.tooltip.IsEmpty());
        CHECK(pin.direction == nodegraph::PinDirection::Input);
        CHECK(info.valueEditable == !HasPinFlag(pin.flags, MaterialPinFlags::HideValue));
        CHECK(&MaterialOutputPinInfoOf(info.pin) == &info);
    }

    // UE 결과 노드 순서: 고전 핀, Customized UV, PDO·ShadingModel·두께·변위, 속성 집합, 맨 끝
    // Surface.
    CHECK(pins[0].key == StringView("BaseColor"));
    CHECK(pins[16].key == StringView("CustomizedUv0"));
    CHECK(pins[16].displayName == StringView("Customized UV0"));
    CHECK(pins[28].key == StringView("Attributes"));
    CHECK(pins[29].key == StringView("Surface"));
    CHECK(pins[29].displayName == StringView("Surface"));
    // UE-219232 핀은 값 상자가 없다. Customized UV도(Rocks 편차).
    CHECK(!MaterialOutputPinInfoOf(P::WorldPositionOffset).valueEditable);
    CHECK(!MaterialOutputPinInfoOf(P::Anisotropy).valueEditable);
    CHECK(!MaterialOutputPinInfoOf(P::PixelDepthOffset).valueEditable);
    CHECK(!MaterialOutputPinInfoOf(P::Displacement).valueEditable);
    CHECK(!MaterialOutputPinInfoOf(P::CustomizedUv3).valueEditable);
    CHECK(MaterialOutputPinInfoOf(P::BaseColor).valueEditable);
    CHECK(MaterialOutputPinInfoOf(P::SurfaceThickness).valueEditable);
    // UE 제품 이름이 없는 툴팁이다(19.5절).
    CHECK(MaterialOutputPinInfoOf(P::SurfaceThickness).tooltip ==
          StringView(
              "Defines the surface's thickness when Thin Surface is enabled on the material."));
}

TEST(MaterialOutputPins_FindByKey) {
    CHECK(FindMaterialOutputPin("Surface").Value() == P::Surface);
    CHECK(FindMaterialOutputPin("CustomizedUv7").Value() == P::CustomizedUv7);
    CHECK(FindMaterialOutputPin("SubsurfaceColor").Value() == P::SubsurfaceColor);
    CHECK(!FindMaterialOutputPin("SubSurfaceColor"));
    CHECK(!FindMaterialOutputPin("FrontMaterial"));
    CHECK(!FindMaterialOutputPin(""));
}

// UE GetShadingModels: 영역 고정, Surface·Volume은 preset 또는 그래프(비면 DefaultLit).
TEST(MaterialOutputPins_ShadingModelsForDomain) {
    const M clothHair[] = {M::Cloth, M::Hair};
    const MaterialShadingModelSet graph = Models(clothHair);
    MaterialTraitsDesc traits = TraitsOf(MaterialDomain::Surface, BlendMode::Opaque);
    traits.shadingModel = M::ClearCoat;
    CHECK(MaterialShadingModelsForDomain(traits, graph) == One(M::ClearCoat));
    traits.shadingModel = M::PreintegratedSkin;
    CHECK(MaterialShadingModelsForDomain(traits, graph) == One(M::PreintegratedSkin));
    traits.shadingModel = M::FromMaterialExpression;
    CHECK(MaterialShadingModelsForDomain(traits, graph) == graph);
    CHECK(MaterialShadingModelsForDomain(traits, MaterialShadingModelSet()) == One(M::DefaultLit));
    traits.domain = MaterialDomain::Volume;
    CHECK(MaterialShadingModelsForDomain(traits, graph) == graph);
    const MaterialDomain unlitDomains[] = {
        MaterialDomain::PostProcess, MaterialDomain::LightFunction, MaterialDomain::UserInterface};
    for (MaterialDomain domain : unlitDomains) {
        traits.domain = domain;
        CHECK(MaterialShadingModelsForDomain(traits, graph) == One(M::Unlit));
    }

    traits.domain = MaterialDomain::DeferredDecal;
    CHECK(MaterialShadingModelsForDomain(traits, graph) == One(M::DefaultLit));
    // FromMaterialExpression은 집합 원소가 아니다.
    MaterialShadingModelSet set;
    set.Add(M::FromMaterialExpression);
    CHECK(set.IsEmpty());
    CHECK(!set.Has(M::FromMaterialExpression));
}

// UE IsVisiblePin(숨은 변환 켬).
TEST(MaterialOutputPins_Visibility) {
    MaterialTraitsDesc surface = TraitsOf(MaterialDomain::Surface, BlendMode::Opaque);
    // Surface 미연결: Attributes 밖 전부, Customized UV는 개수 안만.
    CHECK(Visible(P::BaseColor, surface, false));
    CHECK(Visible(P::ShadingModel, surface, false));
    CHECK(Visible(P::Surface, surface, false));
    CHECK(!Visible(P::Attributes, surface, false));
    CHECK(!Visible(P::CustomizedUv0, surface, false));
    surface.customizedUvCount = 2;
    CHECK(Visible(P::CustomizedUv1, surface, false));
    CHECK(!Visible(P::CustomizedUv2, surface, false));
    // Surface 연결: 아홉 핀만(+ Customized UV).
    const P layered[] = {P::Opacity,          P::OpacityMask,      P::WorldPositionOffset,
                         P::AmbientOcclusion, P::Refraction,       P::PixelDepthOffset,
                         P::Surface,          P::SurfaceThickness, P::Displacement};
    for (const MaterialOutputPinInfo& info : MaterialOutputPins()) {
        bool expected = false;
        for (P pin : layered) {
            expected = expected || pin == info.pin;
        }

        if (info.pin == P::CustomizedUv0 || info.pin == P::CustomizedUv1) {
            expected = true;
        }

        CHECK(Visible(info.pin, surface, true) == expected);
    }

    // 속성 집합: Attributes와 Surface만.
    MaterialTraitsDesc attributes = surface;
    attributes.useMaterialAttributes = true;
    for (const MaterialOutputPinInfo& info : MaterialOutputPins()) {
        CHECK(Visible(info.pin, attributes, false) ==
              (info.pin == P::Attributes || info.pin == P::Surface));
    }

    // UI: Surface·Opacity·OpacityMask·WPO, 미연결이면 Emissive, Customized UV는 개수 안.
    MaterialTraitsDesc ui = TraitsOf(MaterialDomain::UserInterface, BlendMode::Translucent);
    ui.customizedUvCount = 1;
    CHECK(Visible(P::EmissiveColor, ui, false));
    CHECK(!Visible(P::EmissiveColor, ui, true));
    CHECK(Visible(P::Surface, ui, false));
    CHECK(Visible(P::Opacity, ui, true));
    CHECK(Visible(P::WorldPositionOffset, ui, false));
    CHECK(Visible(P::CustomizedUv0, ui, false));
    CHECK(!Visible(P::CustomizedUv1, ui, false));
    CHECK(!Visible(P::BaseColor, ui, false));
    CHECK(!Visible(P::AmbientOcclusion, ui, false));
}

// UE IsPropertyActive_Internal 갈래별 기대 테이블이다.
TEST(MaterialOutputPins_ActivityTable) {
    struct Row {
        MaterialDomain domain;
        BlendMode blend;
        M model;
        bool surface;
        P pin;
        bool expected;
    };

    using D = MaterialDomain;
    using B = BlendMode;
    const Row rows[] = {
        // Surface는 어디서나 활성(숨은 변환).
        {D::Surface, B::Opaque, M::Unlit, false, P::Surface, true},
        {D::LightFunction, B::Opaque, M::Unlit, false, P::Surface, true},
        // PostProcess: 미연결 Emissive(+알파 출력 Opacity), 연결 AlphaComposite Opacity.
        {D::PostProcess, B::Opaque, M::Unlit, false, P::EmissiveColor, true},
        {D::PostProcess, B::Opaque, M::Unlit, false, P::Opacity, false},
        {D::PostProcess, B::Opaque, M::Unlit, false, P::WorldPositionOffset, false},
        {D::PostProcess, B::AlphaComposite, M::Unlit, true, P::Opacity, true},
        {D::PostProcess, B::Translucent, M::Unlit, true, P::Opacity, false},
        {D::PostProcess, B::Opaque, M::Unlit, true, P::EmissiveColor, false},
        // LightFunction: Emissive만, 연결이면 없음.
        {D::LightFunction, B::Opaque, M::Unlit, false, P::EmissiveColor, true},
        {D::LightFunction, B::Opaque, M::Unlit, false, P::WorldPositionOffset, false},
        {D::LightFunction, B::Opaque, M::Unlit, true, P::EmissiveColor, false},
        // DeferredDecal 연결: WPO·AO·AlphaComposite Opacity.
        {D::DeferredDecal, B::Translucent, M::DefaultLit, true, P::AmbientOcclusion, true},
        {D::DeferredDecal, B::Translucent, M::DefaultLit, true, P::WorldPositionOffset, true},
        {D::DeferredDecal, B::Translucent, M::DefaultLit, true, P::BaseColor, false},
        {D::DeferredDecal, B::AlphaComposite, M::DefaultLit, true, P::Opacity, true},
        // DeferredDecal 고전: 블렌드 모드별 목록, Customized UV·Attributes·WPO는 늘.
        {D::DeferredDecal, B::Translucent, M::DefaultLit, false, P::Normal, true},
        {D::DeferredDecal, B::Translucent, M::DefaultLit, false, P::AmbientOcclusion, true},
        {D::DeferredDecal, B::AlphaComposite, M::DefaultLit, false, P::Normal, false},
        {D::DeferredDecal, B::AlphaComposite, M::DefaultLit, false, P::Opacity, true},
        {D::DeferredDecal, B::AlphaComposite, M::DefaultLit, false, P::AmbientOcclusion, false},
        {D::DeferredDecal, B::Modulate, M::DefaultLit, false, P::Normal, true},
        {D::DeferredDecal, B::Modulate, M::DefaultLit, false, P::AmbientOcclusion, false},
        {D::DeferredDecal, B::Opaque, M::DefaultLit, false, P::BaseColor, false},
        {D::DeferredDecal, B::Opaque, M::DefaultLit, false, P::CustomizedUv4, true},
        {D::DeferredDecal, B::Opaque, M::DefaultLit, false, P::WorldPositionOffset, true},
        {D::DeferredDecal, B::Translucent, M::DefaultLit, false, P::Roughness, true},
        {D::DeferredDecal, B::Translucent, M::DefaultLit, false, P::SubsurfaceColor, false},
        // Volume: 미연결 Emissive·SubsurfaceColor·BaseColor·AO, 연결이면 Surface만.
        {D::Volume, B::Additive, M::DefaultLit, false, P::SubsurfaceColor, true},
        {D::Volume, B::Additive, M::DefaultLit, false, P::BaseColor, true},
        {D::Volume, B::Additive, M::DefaultLit, false, P::Roughness, false},
        {D::Volume, B::Additive, M::DefaultLit, true, P::AmbientOcclusion, false},
        // UI: WPO·Masked OpacityMask·Customized UV는 늘, 미연결 Emissive·반투명 Opacity(Modulate
        // 밖).
        {D::UserInterface, B::Translucent, M::Unlit, false, P::Opacity, true},
        {D::UserInterface, B::Modulate, M::Unlit, false, P::Opacity, false},
        {D::UserInterface, B::Masked, M::Unlit, false, P::OpacityMask, true},
        {D::UserInterface, B::Translucent, M::Unlit, false, P::OpacityMask, false},
        {D::UserInterface, B::Translucent, M::Unlit, true, P::Opacity, false},
        {D::UserInterface, B::AlphaComposite, M::Unlit, true, P::Opacity, true},
        {D::UserInterface, B::Translucent, M::Unlit, true, P::EmissiveColor, false},
        {D::UserInterface, B::Translucent, M::Unlit, false, P::CustomizedUv0, true},
        {D::UserInterface, B::Translucent, M::Unlit, false, P::BaseColor, false},
        // Surface 연결(Substrate 갈래).
        {D::Surface, B::Opaque, M::DefaultLit, true, P::BaseColor, false},
        {D::Surface, B::Opaque, M::DefaultLit, true, P::AmbientOcclusion, true},
        {D::Surface, B::Opaque, M::Unlit, true, P::AmbientOcclusion, false},
        {D::Surface, B::Translucent, M::DefaultLit, true, P::Opacity, false},
        {D::Surface, B::AlphaComposite, M::DefaultLit, true, P::Opacity, true},
        {D::Surface, B::Masked, M::DefaultLit, true, P::OpacityMask, true},
        {D::Surface, B::Translucent, M::DefaultLit, true, P::PixelDepthOffset, false},
        {D::Surface, B::Opaque, M::DefaultLit, true, P::PixelDepthOffset, true},
        {D::Surface, B::Opaque, M::DefaultLit, true, P::SurfaceThickness, false},
        {D::Surface, B::Opaque, M::DefaultLit, true, P::Displacement, false},
        {D::Surface, B::Opaque, M::DefaultLit, true, P::CustomizedUv7, true},
        {D::Surface, B::Opaque, M::DefaultLit, true, P::Attributes, true},
        {D::Surface, B::Opaque, M::SingleLayerWater, true, P::Refraction, true},
        // Surface 미연결(고전 갈래).
        {D::Surface, B::Opaque, M::DefaultLit, false, P::BaseColor, true},
        {D::Surface, B::Opaque, M::Unlit, false, P::BaseColor, false},
        {D::Surface, B::Opaque, M::Unlit, false, P::EmissiveColor, true},
        {D::Surface, B::AlphaHoldout, M::DefaultLit, false, P::EmissiveColor, false},
        {D::Surface, B::Opaque, M::DefaultLit, false, P::Opacity, false},
        {D::Surface, B::Translucent, M::DefaultLit, false, P::Opacity, true},
        {D::Surface, B::Modulate, M::DefaultLit, false, P::Opacity, false},
        {D::Surface, B::Opaque, M::Subsurface, false, P::Opacity, true},
        {D::Surface, B::Opaque, M::Eye, false, P::Opacity, true},
        {D::Surface, B::Opaque, M::SingleLayerWater, false, P::Opacity, true},
        {D::Surface, B::Opaque, M::DefaultLit, false, P::Anisotropy, true},
        {D::Surface, B::Opaque, M::Cloth, false, P::Anisotropy, false},
        {D::Surface, B::Opaque, M::ClearCoat, false, P::Tangent, true},
        {D::Surface, B::Opaque, M::PreintegratedSkin, false, P::SubsurfaceColor, true},
        {D::Surface, B::Opaque, M::SubsurfaceProfile, false, P::SubsurfaceColor, false},
        {D::Surface, B::Opaque, M::SubsurfaceProfile, false, P::CustomData0, true},
        {D::Surface, B::Opaque, M::Hair, false, P::CustomData1, false},
        {D::Surface, B::Opaque, M::Eye, false, P::CustomData1, true},
        {D::Surface, B::Opaque, M::DefaultLit, false, P::ShadingModel, false},
        {D::Surface, B::Opaque, M::DefaultLit, false, P::SurfaceThickness, false},
        {D::Surface, B::Opaque, M::DefaultLit, false, P::Surface, true},
        {D::Surface, B::Opaque, M::DefaultLit, false, P::Attributes, true},
        {D::Surface, B::Opaque, M::DefaultLit, false, P::Refraction, false},
        {D::Surface, B::Opaque, M::SingleLayerWater, false, P::Refraction, true},
    };
    for (const Row& row : rows) {
        const MaterialTraitsDesc traits = TraitsOf(row.domain, row.blend);
        CHECK(Active(row.pin, traits, row.surface, One(row.model)) == row.expected);
    }

    // UI: Surface 연결이어도 Masked면 OpacityMask다.
    CHECK(Active(P::OpacityMask, TraitsOf(MaterialDomain::UserInterface, BlendMode::Masked), true,
                 One(M::Unlit)));
    // 섞인 집합: Unlit이 있으면 IsLit이 아니고(BaseColor·AO 비활성), 모델별 핀은 집합 안 하나로
    // 활성이다(UE FMaterialShadingModelField::HasAnyShadingModel).
    MaterialShadingModelSet unlitHair = One(M::Unlit);
    unlitHair.Add(M::Hair);
    CHECK(!unlitHair.IsLit());
    const MaterialTraitsDesc surfaceOpaque = TraitsOf(MaterialDomain::Surface, BlendMode::Opaque);
    CHECK(!Active(P::BaseColor, surfaceOpaque, false, unlitHair));
    CHECK(!Active(P::AmbientOcclusion, surfaceOpaque, false, unlitHair));
    CHECK(Active(P::CustomData0, surfaceOpaque, false, unlitHair));
    CHECK(Active(P::EmissiveColor, surfaceOpaque, false, unlitHair));

    // traits 갈래: PostProcess 알파 출력, ShadingModel 핀, 두께, 테셀레이션, 굴절, 반투명 velocity,
    // 반투명 조명 방식.
    MaterialTraitsDesc post = TraitsOf(MaterialDomain::PostProcess, BlendMode::Opaque);
    post.postProcess.outputAlpha = true;
    CHECK(Active(P::Opacity, post, false, One(M::Unlit)));
    MaterialTraitsDesc fromGraph = TraitsOf(MaterialDomain::Surface, BlendMode::Opaque);
    fromGraph.shadingModel = M::FromMaterialExpression;
    CHECK(Active(P::ShadingModel, fromGraph, false, One(M::DefaultLit)));
    CHECK(!Active(P::ShadingModel, fromGraph, true, One(M::DefaultLit)));
    MaterialTraitsDesc thin = TraitsOf(MaterialDomain::Surface, BlendMode::Opaque);
    thin.thinSurface = true;
    CHECK(Active(P::SurfaceThickness, thin, true, One(M::DefaultLit)));
    CHECK(!Active(P::SurfaceThickness, thin, false, One(M::DefaultLit)));
    MaterialTraitsDesc tessellated = TraitsOf(MaterialDomain::Surface, BlendMode::Opaque);
    tessellated.displacement.enableTessellation = true;
    CHECK(Active(P::Displacement, tessellated, false, One(M::DefaultLit)));
    CHECK(Active(P::Displacement, tessellated, true, One(M::DefaultLit)));
    MaterialTraitsDesc refracting = TraitsOf(MaterialDomain::Surface, BlendMode::Translucent);
    // 굴절 방식이 None이면 옛 usesDistortion 칸이 켜져 있어도 굴절을 쓰지 않는다(UE
    // Material.cpp:5392).
    refracting.usesDistortion = true;
    CHECK(!UsesDistortion(refracting));
    CHECK(!Active(P::Refraction, refracting, false, One(M::DefaultLit)));
    CHECK(!Active(P::Refraction, refracting, true, One(M::DefaultLit)));
    CHECK(!Active(P::Normal, refracting, false, One(M::Unlit)));
    // 에디터가 만든 머티리얼처럼 굴절 방식만 고른 때다.
    refracting.usesDistortion = false;
    refracting.refractionMethod = RefractionMethod::IndexOfRefraction;
    CHECK(UsesDistortion(refracting));
    CHECK(Active(P::Refraction, refracting, false, One(M::DefaultLit)));
    CHECK(Active(P::Refraction, refracting, true, One(M::DefaultLit)));
    refracting.refractionMethod = RefractionMethod::IndexOfRefractionFromF0;
    CHECK(!Active(P::Refraction, refracting, false, One(M::DefaultLit)));
    // 굴절 방식이 있으면 Unlit이어도 Normal이 활성이다(IOR-from-F0 포함).
    CHECK(Active(P::Normal, refracting, false, One(M::Unlit)));
    MaterialTraitsDesc nonDirectional = TraitsOf(MaterialDomain::Surface, BlendMode::Translucent);
    nonDirectional.translucency.lightingMode = TranslucencyLightingMode::VolumetricNonDirectional;
    nonDirectional.refractionMethod = RefractionMethod::PixelNormalOffset;
    CHECK(Active(P::Normal, nonDirectional, false, One(M::DefaultLit)));
    // Modulate·AlphaHoldout은 굴절 방식이 있어도 Refraction을 받지 않는다.
    for (const BlendMode blend : {BlendMode::Modulate, BlendMode::AlphaHoldout}) {
        MaterialTraitsDesc rejected = TraitsOf(MaterialDomain::Surface, blend);
        rejected.refractionMethod = RefractionMethod::IndexOfRefraction;
        CHECK(!UsesDistortion(rejected));
        CHECK(!Active(P::Refraction, rejected, false, One(M::DefaultLit)));
    }

    MaterialTraitsDesc velocity = TraitsOf(MaterialDomain::Surface, BlendMode::Translucent);
    CHECK(!Active(P::PixelDepthOffset, velocity, false, One(M::DefaultLit)));
    velocity.outputTranslucentVelocity = true;
    CHECK(Active(P::PixelDepthOffset, velocity, false, One(M::DefaultLit)));
    MaterialTraitsDesc volumetric = TraitsOf(MaterialDomain::Surface, BlendMode::Translucent);
    volumetric.translucency.lightingMode = TranslucencyLightingMode::VolumetricDirectional;
    CHECK(!Active(P::Roughness, volumetric, false, One(M::DefaultLit)));
    CHECK(Active(P::Normal, volumetric, false, One(M::DefaultLit)));
    volumetric.translucency.lightingMode = TranslucencyLightingMode::VolumetricNonDirectional;
    CHECK(!Active(P::Normal, volumetric, false, One(M::DefaultLit)));
    volumetric.translucency.lightingMode = TranslucencyLightingMode::SurfacePerPixelLighting;
    CHECK(Active(P::Roughness, volumetric, false, One(M::DefaultLit)));
    CHECK(Active(P::Normal, volumetric, false, One(M::DefaultLit)));
    // UE IsLit: Unlit이 섞이면 lit이 아니다.
    const M mixed[] = {M::DefaultLit, M::Unlit};
    MaterialTraitsDesc opaque = TraitsOf(MaterialDomain::Surface, BlendMode::Opaque);
    CHECK(!Active(P::BaseColor, opaque, false, Models(mixed)));
}

// UE GetAttributeOverrideForMaterial과 Refraction 꼬리다.
TEST(MaterialOutputPins_DisplayNames) {
    MaterialOutputPinLabel storage;
    const MaterialTraitsDesc surface = TraitsOf(MaterialDomain::Surface, BlendMode::Opaque);
    CHECK(Label(P::BaseColor, surface, false, One(M::DefaultLit), storage) ==
          StringView("Base Color"));
    CHECK(Label(P::Opacity, surface, true, One(M::DefaultLit), storage) ==
          StringView("Opacity Override"));
    CHECK(Label(P::Metallic, surface, false, One(M::Hair), storage) == StringView("Scatter"));
    CHECK(Label(P::Normal, surface, false, One(M::Hair), storage) == StringView("Tangent"));
    CHECK(Label(P::SubsurfaceColor, surface, false, One(M::Cloth), storage) ==
          StringView("Fuzz Color"));
    CHECK(Label(P::CustomData0, surface, false, One(M::SubsurfaceProfile), storage) ==
          StringView("Curvature"));
    CHECK(Label(P::CustomData1, surface, false, One(M::ClearCoat), storage) ==
          StringView("Clear Coat Roughness"));
    CHECK(Label(P::CustomData0, surface, false, One(M::DefaultLit), storage) ==
          StringView("Custom Data 0"));
    // 여러 모델: 이름을 " or "로 잇고, 이름을 바꾸지 않는 모델이 남을 때만 기본 이름을 붙인다.
    const M hairEye[] = {M::Hair, M::Eye};
    CHECK(Label(P::Metallic, surface, false, Models(hairEye), storage) ==
          StringView("Scatter or Curvature"));
    const M hairLit[] = {M::Hair, M::DefaultLit};
    CHECK(Label(P::Metallic, surface, false, Models(hairLit), storage) ==
          StringView("Scatter or Metallic"));
    const M all[] = {M::ClearCoat, M::Hair, M::Cloth, M::Eye, M::SubsurfaceProfile, M::DefaultLit};
    CHECK(Label(P::CustomData0, surface, false, Models(all), storage) ==
          StringView("Clear Coat or Backlit or Cloth or Iris Mask or Curvature or Custom Data 0"));
    // 영역 이름.
    const MaterialTraitsDesc ui = TraitsOf(MaterialDomain::UserInterface, BlendMode::Translucent);
    CHECK(Label(P::EmissiveColor, ui, false, One(M::Unlit), storage) == StringView("Final Color"));
    CHECK(Label(P::WorldPositionOffset, ui, false, One(M::Unlit), storage) ==
          StringView("Screen Position"));
    const MaterialTraitsDesc volume = TraitsOf(MaterialDomain::Volume, BlendMode::Additive);
    CHECK(Label(P::BaseColor, volume, false, One(M::DefaultLit), storage) == StringView("Albedo"));
    CHECK(Label(P::SubsurfaceColor, volume, false, One(M::Cloth), storage) ==
          StringView("Extinction"));
    // 굴절 방식 꼬리.
    MaterialTraitsDesc refraction = surface;
    const struct {
        RefractionMethod method;
        StringView text;
    } suffixes[] = {{RefractionMethod::None, "Refraction (Disabled)"},
                    {RefractionMethod::IndexOfRefraction, "Refraction (IOR)"},
                    {RefractionMethod::PixelNormalOffset, "Refraction (Pixel Normal Offset)"},
                    {RefractionMethod::Offset2D, "Refraction (2D Offset)"},
                    {RefractionMethod::IndexOfRefractionFromF0, "Refraction (IOR from F0)"}};
    for (const auto& item : suffixes) {
        refraction.refractionMethod = item.method;
        CHECK(Label(P::Refraction, refraction, false, One(M::DefaultLit), storage) == item.text);
    }

    CHECK(Label(P::Surface, surface, false, One(M::DefaultLit), storage) == StringView("Surface"));
    CHECK(Label(P::CustomizedUv2, surface, false, One(M::DefaultLit), storage) ==
          StringView("Customized UV2"));
}

} // namespace material_output_pins_tests_file
