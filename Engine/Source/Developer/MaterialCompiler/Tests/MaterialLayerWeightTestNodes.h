#pragma once

#include "MaterialNodeTestSupport.h"

#include <Core/Optional.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>

// 칠 layer weight를 읽는 시험 노드 묶음이다(Docs/Design/Terrain 14.6.2절). 지형 노드(TN5c)보다 먼저
// 번역 함수 하나만 본다.
//
// - Test.LayerWeight: MaterialLoweringContext::StaticLayerWeight의 결과를 낸다. 속성 constant의 r은
//   WeightLayerNames의 번호, g는 미리보기 weight다(음수면 없음). layer가 없으면
//   AbsentLayerWeight를 낸다.
// - Test.LayerBlend: 첫 layer가 있으면 lerp(Base, Layer, weight), 없으면 Base다. 없을 때는 Layer
//   입력을 번역하지 않는다.
namespace material_node_test_support {

inline constexpr StringView LayerWeightType = "Test.LayerWeight";
inline constexpr StringView LayerBlendType = "Test.LayerBlend";
inline constexpr StringView WeightLayerNames[] = {"Grass", "gRASS", "Rock", ""};
inline constexpr float GrassLayer = 0.0f;
inline constexpr float GrassOtherCaseLayer = 1.0f;
inline constexpr float RockLayer = 2.0f;
inline constexpr float UnnamedLayer = 3.0f;
inline constexpr float NoPreviewWeight = -1.0f;
// 도달 판정의 1, 미리보기 weight와 겹치지 않는 값이다.
inline constexpr float AbsentLayerWeight = 0.75f;

inline Result<void> LowerTestLayerWeight(MaterialLoweringContext& context) noexcept {
    float settings[MaxIrComponents] = {};
    auto read = context.ReadColor("constant", settings);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    const Optional<float> preview =
        settings[1] < 0.0f ? Optional<float>() : Optional<float>(settings[1]);
    IrValueId weight = NoIrValue;
    auto found = context.StaticLayerWeight(WeightLayerNames[static_cast<usize>(settings[0])],
                                           preview, weight);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (found.Value()) {
        return context.Output("Result", weight);
    }

    auto absent = context.FloatScalar(AbsentLayerWeight);
    return absent ? context.Output("Result", absent.Value())
                  : Result<void>::Failure(absent.Error());
}

inline Result<void> LowerTestLayerBlend(MaterialLoweringContext& context) noexcept {
    auto base = context.Input("Base");
    IrValueId weight = NoIrValue;
    auto found = context.StaticLayerWeight(WeightLayerNames[0], Optional<float>(), weight);
    if (!base || !found) {
        return Result<void>::Failure(!base ? base.Error() : found.Error());
    }

    if (!found.Value()) {
        return context.Output("Result", base.Value());
    }

    auto layer = context.Input("Layer");
    if (!layer) {
        return Result<void>::Failure(layer.Error());
    }

    if (base.Value() == NoIrValue || layer.Value() == NoIrValue || weight == NoIrValue) {
        return Result<void>::Success();
    }

    auto mixed = context.Lerp(base.Value(), layer.Value(), weight);
    return mixed ? context.Output("Result", mixed.Value()) : Result<void>::Failure(mixed.Error());
}

inline constexpr MaterialPinDefinition TestLayerBlendPins[] = {
    MaterialInput("Base", MaterialPinType::Numeric, "Base", {}, MaterialPinFlags::HideValue),
    MaterialInput("Layer", MaterialPinType::Numeric, "Layer", {}, MaterialPinFlags::HideValue),
    MaterialOutput("Result", MaterialPinType::Numeric, "Result"),
};
// constexpr가 아닌 까닭은 MaterialNodeTestSupport.h의 TestNodes와 같다.
inline const MaterialNodeDefinition TestLayerWeightNodes[] = {
    MaterialNode(LayerWeightType)
        .Properties(&GeneratedType<Constant4Properties>::Schema)
        .Pins(TestCheckerPins)
        .Menu("Layer Weight", "Test", "", "Outputs the painted weight of a layer."),
    MaterialNode(LayerBlendType)
        .Pins(TestLayerBlendPins)
        .Menu("Layer Blend", "Test", "", "Blends a painted layer over the base."),
};
inline constexpr Span<const MaterialNodeDefinition> TestLayerWeightLists[] = {TestLayerWeightNodes};
inline constexpr MaterialLoweringEntry TestLayerWeightEntries[] = {
    {LayerWeightType, &LowerTestLayerWeight},
    {LayerBlendType, &LowerTestLayerBlend, true},
};
inline constexpr MaterialLoweringTable TestLayerWeightLowerings{TestLayerWeightEntries};

// 시험 노드 묶음이다. RegisterMaterialNodes에 넘긴다.
inline MaterialNodeModuleDesc TestLayerWeightModule() noexcept {
    MaterialNodeModuleDesc desc;
    desc.name = "TestLayerWeightNodes";
    desc.definitions = TestLayerWeightLists;
    desc.lowerings = &TestLayerWeightLowerings;
    return desc;
}

// Test.LayerWeight의 속성이다(layer는 GrassLayer 등, preview는 음수면 없음).
inline Constant4Properties LayerWeightProperties(float layer,
                                                 float preview = NoPreviewWeight) noexcept {
    Constant4Properties properties;
    properties.constant.r = layer;
    properties.constant.g = preview;
    return properties;
}

} // namespace material_node_test_support
