#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCompiler/MaterialLoweringContext.h>
#include <MaterialCompiler/MaterialNodeModule.h>
#include <MaterialSchema/MaterialAssetReferenceField.h>
#include <MaterialSchema/Nodes/Constants/Constant4Properties.generated.h>
#include <MaterialSchema/Nodes/Constants/Constant4Properties.h>
#include <MaterialSchema/Nodes/Constants/ConstantProperties.generated.h>
#include <MaterialSchema/Nodes/Constants/ConstantProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <MaterialSchema/Nodes/Switches/StaticSwitchProperties.generated.h>
#include <MaterialSchema/Nodes/Switches/StaticSwitchProperties.h>
#include <NodeGraph/NodePropertyReader.h>

// 모듈이 등록하는 머티리얼 노드의 시험용 묶음이다(Docs/Design/Terrain 14.6.1절). 공개
// API(MaterialLoweringContext)만 써서 만든 노드 다섯이다. 속성은 엔진 노드의 속성 struct를 빌린다.
//
// - Test.WeightedBlend: layer를 weight로 섞는다. 속성 constant의 r·g·b·a가 layer 0–3의
//   weight이고, 음수면 그 layer의 핀이 없고 0이면 핀은 있지만 쓰지 않는다. 수와 속성 집합을 받는다.
// - Test.Choose: 속성 defaultValue가 참이면 First, 아니면 Second를 고른다.
// - Test.Checker: 텍스처 좌표(속성 r이 채널)로 산술 함수를 모두 지나는 스칼라를 낸다.
// - Test.WeightsOutput: 입력 수가 변하는 사용자 출력이다. 속성 layers의 원소마다 핀 Weight<번호>가
//   있고, visible이 거짓인 원소가 있으면 속성 검사가 오류를 낸다.
// - Test.GlowOutput: 입력이 정해진 사용자 출력이다: Color(필수), Strength(기본 1), Shift(없으면
//   만들지 않는다).
//
// 물리 재질 출력을 보는 시험은 따로 묶은 PhysicalOutputModule을 쓴다(MaterialSystem 21.4절):
//
// - Test.PhysicalOutput: 출력마다 물리 재질을 주는 사용자 출력이다. 속성 layers의 원소마다 핀
//   Weight<번호>가 있고 원소의 layer가 그 출력의 물리 재질이다.
namespace material_node_test_support {

using namespace rocks;
using namespace rocks::material;

inline constexpr StringView WeightedBlendType = "Test.WeightedBlend";
inline constexpr StringView ChooseType = "Test.Choose";
inline constexpr StringView CheckerType = "Test.Checker";
inline constexpr StringView WeightsOutputType = "Test.WeightsOutput";
inline constexpr StringView GlowOutputType = "Test.GlowOutput";
inline constexpr StringView PhysicalOutputType = "Test.PhysicalOutput";
inline constexpr StringView PhysicalAssetField = "layers[].layer";
inline constexpr StringView HiddenWeightMessage = "Weight layer is hidden.";
inline constexpr StringView LayerPinKeys[MaxIrComponents] = {"Layer0", "Layer1", "Layer2",
                                                             "Layer3"};

inline Result<void> WeightedBlendPins(const nodegraph::DynamicPinsInput& input,
                                      nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(scratch, input.node.properties.bytes.View(),
                                                      GeneratedType<Constant4Properties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto color = reader.Value().OpenStruct("constant", GeneratedType<LinearColor>::Schema());
    if (!color) {
        return Result<void>::Failure(color.Error());
    }

    constexpr StringView Channels[MaxIrComponents] = {"r", "g", "b", "a"};
    for (usize index = 0; index < MaxIrComponents; ++index) {
        auto weight = color.Value().ReadFloat(Channels[index], 0.0f);
        if (!weight) {
            return Result<void>::Failure(weight.Error());
        }

        if (weight.Value() < 0.0f) {
            continue;
        }

        auto key = input.names.TryIntern(LayerPinKeys[index]);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        nodegraph::PinDescriptor pin = nodegraph::InputPin(
            key.Value(), ToPinTypeId(MaterialPinType::Any), LayerPinKeys[index]);
        pin.valuePolicy = nodegraph::PinValuePolicy::Hidden;
        if (auto added = out.Add(pin); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// layer 속성 집합을 blended에 alpha만큼 섞는다. 한쪽에만 있는 칸은 기본값과 섞는다.
inline Result<void> BlendLayerAttributes(MaterialLoweringContext& context,
                                         Array<MaterialAttributeEntry>& blended,
                                         Span<const MaterialAttributeEntry> layer,
                                         IrValueId alpha) noexcept {
    SystemAllocator scratch;
    Array<MaterialAttributeEntry> merged(scratch);
    const Span<const MaterialAttributeEntry> sides[] = {blended.View(), layer};
    for (const Span<const MaterialAttributeEntry> side : sides) {
        for (const MaterialAttributeEntry& entry : side) {
            bool seen = false;
            for (const MaterialAttributeEntry& item : merged) {
                seen = seen || item.id == entry.id;
            }

            const MaterialAttributeDefinition* definition = context.FindAttribute(entry.id);
            if (seen || definition == nullptr || definition->type == MaterialPinType::Surface) {
                continue;
            }

            auto base = context.AttributeValue(blended.View(), *definition);
            auto over = context.AttributeValue(layer, *definition);
            if (!base || !over) {
                return Result<void>::Failure(!base ? base.Error() : over.Error());
            }

            auto value = definition->type == MaterialPinType::ShadingModel
                             ? context.BlendShadingModel(base.Value(), over.Value(), alpha)
                             : context.Lerp(base.Value(), over.Value(), alpha);
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            if (auto added = merged.TryPushBack(MaterialAttributeEntry{entry.id, value.Value()});
                !added) {
                return added;
            }
        }
    }

    // 옮기면 이 함수의 allocator까지 따라가므로 복사한다.
    blended.Clear();
    return blended.TryAppend(merged.View());
}

inline Result<void> LowerWeightedBlend(MaterialLoweringContext& context) noexcept {
    float weights[MaxIrComponents] = {};
    auto read = context.ReadColor("constant", weights);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    auto pins = context.DynamicPins();
    if (!pins) {
        return Result<void>::Failure(pins.Error());
    }

    bool attributes = false;
    for (const nodegraph::PinDescriptor& pin : pins.Value()) {
        auto traced = context.DynamicInputIsAttributes(pin.key);
        if (!traced) {
            return Result<void>::Failure(traced.Error());
        }

        attributes = attributes || traced.Value();
    }

    SystemAllocator scratch;
    Array<MaterialAttributeEntry> blended(scratch);
    Array<MaterialAttributeEntry> entries(scratch);
    IrValueId sum = NoIrValue;
    float total = 0.0f;
    usize at = 0;
    for (const float weight : weights) {
        if (weight < 0.0f) {
            continue;
        }

        const Name pin = pins.Value()[at++].key;
        if (weight == 0.0f) {
            continue;
        }

        auto value = context.DynamicInput(pin, Optional<float>(), true);
        if (!value || value.Value() == NoIrValue) {
            return value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        }

        if (context.IsAttributes(value.Value()) != attributes) {
            return context.Error(MaterialDiagnosticCode::TypeMismatch, pin,
                                 "Cannot mix MaterialAttributes and non MaterialAttributes nodes");
        }

        const bool first = total == 0.0f;
        total += weight;
        auto alpha = context.FloatScalar(weight / total);
        if (!alpha) {
            return Result<void>::Failure(alpha.Error());
        }

        if (attributes) {
            auto copied = context.ReadAttributes(value.Value(), entries);
            if (!copied) {
                return Result<void>::Failure(copied.Error());
            }

            if (first) {
                blended = Move(entries);
                entries = Array<MaterialAttributeEntry>(scratch);
            } else if (auto mixed =
                           BlendLayerAttributes(context, blended, entries.View(), alpha.Value());
                       !mixed) {
                return mixed;
            }
        } else {
            auto mixed = first ? Move(value) : context.Lerp(sum, value.Value(), alpha.Value());
            if (!mixed) {
                return Result<void>::Failure(mixed.Error());
            }

            sum = mixed.Value();
        }
    }

    // 쓰는 layer가 없으면 빈 속성 집합이나 0이다.
    auto result = attributes      ? context.MakeAttributes(blended.View())
                  : total == 0.0f ? context.Zero(IrFloat(1))
                                  : Result<IrValueId>::Success(sum);
    return result ? context.Output("Result", result.Value())
                  : Result<void>::Failure(result.Error());
}

inline Result<void> LowerChoose(MaterialLoweringContext& context) noexcept {
    bool first = false;
    auto read = context.ReadBool("defaultValue", false, first);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    const StringView others[] = {first ? StringView("Second") : StringView("First")};
    auto value = context.ChooseInput(first ? StringView("First") : StringView("Second"), others);
    return value ? context.Output("Result", value.Value()) : Result<void>::Failure(value.Error());
}

// Test.Checker의 상수다(같은 식을 엔진 노드로 짠 그래프도 쓴다).
inline constexpr float CheckerScale = 8.0f;
inline constexpr float CheckerDivisor = 2.0f;
inline constexpr float CheckerAxis[] = {0.25f, 0.5f};

// 식: p = uv × 8, x = p.x, y = p.y, t = clamp((x − y) / 2, 0, 1),
// 결과 = lerp(min(x, y), max(x, y), t) + dot(append(y, x), (0.25, 0.5)).
inline Result<void> LowerChecker(MaterialLoweringContext& context) noexcept {
    float channel = 0.0f;
    auto read = context.ReadFloat("r", 0.0f, channel);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    // 실패를 모으고 값을 돌려준다(계산마다 확인하지 않는다).
    Result<void> failure = Result<void>::Success();
    const auto take = [&failure](Result<IrValueId> value) noexcept {
        if (!value) {
            failure = Result<void>::Failure(value.Error());
            return NoIrValue;
        }

        return value.Value();
    };
    const uint8 firstComponent[] = {0};
    const uint8 secondComponent[] = {1};
    const IrValueId uv = take(context.TextureCoordinate(static_cast<int64>(channel)));
    const IrValueId scaled = take(context.Multiply(uv, take(context.FloatScalar(CheckerScale))));
    const IrValueId x = take(context.Swizzle(scaled, firstComponent));
    const IrValueId y = take(context.Swizzle(scaled, secondComponent));
    const IrValueId slope = take(
        context.Divide(take(context.Subtract(x, y)), take(context.FloatScalar(CheckerDivisor))));
    const IrValueId t = take(
        context.Clamp(slope, take(context.FloatScalar(0.0f)), take(context.FloatScalar(1.0f))));
    const IrValueId mixed = take(context.Lerp(take(context.Min(x, y)), take(context.Max(x, y)), t));
    const IrValueId offset =
        take(context.Dot(take(context.Append(y, x)), take(context.FloatConstant(CheckerAxis))));
    const IrValueId result = take(context.Add(mixed, offset));
    return failure ? context.Output("Result", result) : Move(failure);
}

inline Result<void> WeightsOutputPins(const nodegraph::DynamicPinsInput& input,
                                      nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(scratch, input.node.properties.bytes.View(),
                                                      GeneratedType<LayerStackDefaults>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto layers =
        reader.Value().OpenStructArray("layers", GeneratedType<LayerStackLayer>::Schema());
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    for (usize index = 0; index < layers.Value().Count(); ++index) {
        StringBuilder<> text(scratch);
        text << "Weight" << static_cast<uint32>(index);
        if (auto status = text.Status(); !status) {
            return status;
        }

        auto key = input.names.TryIntern(text.View());
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        nodegraph::PinDescriptor pin =
            nodegraph::InputPin(key.Value(), ToPinTypeId(MaterialPinType::Numeric), "Weight");
        pin.valuePolicy = nodegraph::PinValuePolicy::Hidden;
        if (auto added = out.Add(pin); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

inline Result<void> CheckWeightsOutput(MaterialLoweringContext& context) noexcept {
    auto properties = context.Properties();
    if (!properties || properties.Value() == nullptr) {
        return properties ? Result<void>::Success() : Result<void>::Failure(properties.Error());
    }

    auto layers =
        properties.Value()->OpenStructArray("layers", GeneratedType<LayerStackLayer>::Schema());
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    for (usize index = 0; index < layers.Value().Count(); ++index) {
        auto layer = layers.Value().Element(index);
        auto visible =
            layer ? layer.Value().ReadBool("visible", true) : Result<bool>::Failure(layer.Error());
        if (!visible) {
            return Result<void>::Failure(visible.Error());
        }

        if (!visible.Value()) {
            return context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                 HiddenWeightMessage);
        }
    }

    return Result<void>::Success();
}

inline constexpr MaterialPinDefinition TestResultPins[] = {
    MaterialOutput("Result", MaterialPinType::Any, "Result"),
};
inline constexpr MaterialPinDefinition TestChoosePins[] = {
    MaterialInput("First", MaterialPinType::Any, "First", {}, MaterialPinFlags::HideValue),
    MaterialInput("Second", MaterialPinType::Any, "Second", {}, MaterialPinFlags::HideValue),
    MaterialOutput("Result", MaterialPinType::Any, "Result"),
};
inline constexpr MaterialPinDefinition TestCheckerPins[] = {
    MaterialOutput("Result", MaterialPinType::Float1, "Result"),
};
// constexpr가 아니다: 모듈을 DLL로 나누면 다른 모듈의 Schema 주소가 상수식이 아니다.
inline const MaterialNodeDefinition TestNodes[] = {
    MaterialNode(WeightedBlendType)
        .Properties(&GeneratedType<Constant4Properties>::Schema)
        .Pins(TestResultPins)
        .DynamicPins(&WeightedBlendPins)
        .Menu("Weighted Blend", "Test", "", "Blends the layers by weight."),
    MaterialNode(ChooseType)
        .Properties(&GeneratedType<StaticSwitchProperties>::Schema)
        .Pins(TestChoosePins)
        .Menu("Choose", "Test", "", "Chooses one of the inputs."),
    MaterialNode(CheckerType)
        .Properties(&GeneratedType<ConstantProperties>::Schema)
        .Pins(TestCheckerPins)
        .Menu("Checker", "Test", "", "Calculates a pattern from a texture coordinate."),
};
inline constexpr MaterialPinDefinition TestGlowPins[] = {
    MaterialInput("Color", MaterialPinType::Float3, "Color", {}, MaterialPinFlags::HideValue),
    MaterialInput("Strength", MaterialPinType::Float1, "Strength", {}, MaterialPinFlags::HideValue),
    MaterialInput("Shift", MaterialPinType::Float2, "Shift", {}, MaterialPinFlags::HideValue),
};
inline const MaterialNodeDefinition TestWeightsNode =
    MaterialNode(WeightsOutputType)
        .Properties(&GeneratedType<LayerStackDefaults>::Schema)
        .DynamicPins(&WeightsOutputPins)
        .Menu("Weights Output", "Test", "", "Outputs one weight per layer.");
inline constexpr MaterialNodeDefinition TestGlowNode =
    MaterialNode(GlowOutputType)
        .Pins(TestGlowPins)
        .Menu("Glow Output", "Test", "", "Outputs a glow color.");
inline const MaterialNodeDefinition TestOutputNodes[] = {TestWeightsNode, TestGlowNode};
inline constexpr MaterialCustomOutputInput TestGlowInputs[] = {
    MaterialRequiredOutputInput("Color", 3),
    MaterialOutputInput("Strength", 1, 1.0f),
    MaterialOptionalOutputInput("Shift", 2),
};

// Test.WeightsOutput의 출력 정의다.
constexpr MaterialCustomOutputKind TestWeightsKind(
    MaterialCustomOutputMissing missing,
    MaterialCustomOutputFrequency frequency = MaterialCustomOutputFrequency::Pixel) noexcept {
    return MaterialDynamicCustomOutput(WeightsOutputType, "TestWeights", "TESTWEIGHTS", 1, missing,
                                       frequency);
}

// Test.GlowOutput의 출력 정의다.
constexpr MaterialCustomOutputKind TestGlowKind(
    MaterialCustomOutputFrequency frequency = MaterialCustomOutputFrequency::Pixel) noexcept {
    return MaterialCustomOutput(GlowOutputType, "TestGlow", "TESTGLOW", TestGlowInputs, frequency);
}

inline constexpr MaterialCustomOutputKind TestOutputs[] = {
    TestWeightsKind(MaterialCustomOutputMissing::Zero), TestGlowKind()};
inline constexpr MaterialOutputCheck TestOutputChecks[] = {
    {WeightsOutputType, &CheckWeightsOutput},
};
// 값을 내는 노드만이다(출력 노드가 없는 등록을 보는 시험).
inline constexpr Span<const MaterialNodeDefinition> TestValueLists[] = {TestNodes};
inline constexpr Span<const MaterialNodeDefinition> TestNodeLists[] = {TestNodes, TestOutputNodes};
inline constexpr MaterialLoweringEntry TestLoweringEntries[] = {
    {WeightedBlendType, &LowerWeightedBlend, true},
    {ChooseType, &LowerChoose, true},
    {CheckerType, &LowerChecker},
};
inline constexpr MaterialLoweringTable TestLowerings{TestLoweringEntries, TestOutputChecks};

// 시험 노드 묶음이다. RegisterMaterialNodes에 넘긴다.
inline MaterialNodeModuleDesc TestNodeModule(ModuleLease lease = {}) noexcept {
    MaterialNodeModuleDesc desc;
    desc.name = "TestNodes";
    desc.definitions = TestNodeLists;
    desc.customOutputs = TestOutputs;
    desc.lowerings = &TestLowerings;
    desc.lease = Move(lease);
    return desc;
}

// constexpr가 아니다: 모듈을 DLL로 나누면 다른 모듈의 Schema 주소가 상수식이 아니다.
inline const MaterialAssetReferenceField TestPhysicalReferences[] = {
    {PhysicalAssetField, MaterialAssetReferenceRole::PhysicalMaterial,
     &GeneratedType<LayerStackLayer>::Schema},
};
inline const MaterialNodeDefinition TestPhysicalNodes[] = {
    MaterialNode(PhysicalOutputType)
        .Properties(&GeneratedType<LayerStackDefaults>::Schema)
        .DynamicPins(&WeightsOutputPins)
        .AssetReferences(TestPhysicalReferences)
        .Menu("Physical Output", "Test", "", "Outputs one weight per physical material."),
};

// Test.PhysicalOutput의 출력 정의다. 연결하지 않은 핀은 0이다.
constexpr MaterialCustomOutputKind TestPhysicalKind(
    MaterialCustomOutputFrequency frequency = MaterialCustomOutputFrequency::Pixel) noexcept {
    return MaterialDynamicCustomOutput(PhysicalOutputType, "TestPhysical", "TESTPHYSICAL", 1,
                                       MaterialCustomOutputMissing::Zero, frequency)
        .PhysicalMaterials(PhysicalAssetField);
}

inline constexpr MaterialCustomOutputKind TestPhysicalOutputs[] = {TestPhysicalKind()};
inline constexpr Span<const MaterialNodeDefinition> TestPhysicalLists[] = {TestNodes,
                                                                           TestPhysicalNodes};
inline constexpr MaterialLoweringTable TestPhysicalLowerings{TestLoweringEntries, {}};

// 물리 재질 출력이 든 묶음이다. TestNodeModule과 함께 등록하지 않는다(값 노드가 겹친다).
inline MaterialNodeModuleDesc
PhysicalOutputModule(Span<const MaterialCustomOutputKind> outputs = TestPhysicalOutputs) noexcept {
    MaterialNodeModuleDesc desc;
    desc.name = "TestPhysical";
    desc.definitions = TestPhysicalLists;
    desc.customOutputs = outputs;
    desc.lowerings = &TestPhysicalLowerings;
    return desc;
}

// 원소마다 물리 재질이 assets인 Test.PhysicalOutput 속성이다.
inline bool MakePhysicalProperties(Allocator& allocator, Span<const Guid> assets,
                                   LayerStackDefaults& out) noexcept {
    for (const Guid& asset : assets) {
        LayerStackLayer layer(allocator);
        layer.layer.assetId = AssetId{asset};
        if (!out.layers.TryPushBack(Move(layer))) {
            return false;
        }
    }

    return true;
}

// 사본 수를 세는 lease다(0이면 모듈을 내릴 수 있다).
struct CountedModuleLease {
    ModuleLease Acquire() noexcept {
        auto lease = ModuleLease::Acquire(
            this,
            [](void* context) noexcept { ++static_cast<CountedModuleLease*>(context)->count; },
            [](void* context) noexcept { --static_cast<CountedModuleLease*>(context)->count; });
        return lease ? Move(lease.Value()) : ModuleLease();
    }

    int32 count = 0;
};

} // namespace material_node_test_support
