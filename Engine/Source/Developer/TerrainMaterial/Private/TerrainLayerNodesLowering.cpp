#include "TerrainAttributeBlend.h"
#include "TerrainLoweringValues.h"
#include "TerrainNodeLowerings.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Optional.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Terrain/TerrainEngineAssetIds.h>

// layer 하나를 읽는 지형 노드의 번역이다(Docs/Design/Terrain 14.6.3절): LayerWeight, LayerSample,
// LayerSwitch, VisibilityMask.
namespace rocks::terrain_material {

namespace {

using material::IrValueId;
using material::MaterialAttributeDefinition;
using material::MaterialAttributeEntry;
using material::MaterialDiagnosticCode;
using material::MaterialLoweringContext;
using material::MaterialPinType;
using material::NoIrValue;

constexpr StringView BasePin = "Base";
constexpr StringView LayerPin = "Layer";
constexpr StringView LayerUsedPin = "LayerUsed";
constexpr StringView LayerNotUsedPin = "LayerNotUsed";
constexpr StringView ConstBaseFields[] = {"x", "y", "z"};
constexpr usize ConstBaseComponents = sizeof(ConstBaseFields) / sizeof(ConstBaseFields[0]);

// parameterName의 원문이다(노드 속성 byte를 빌린다). 읽지 못하면 진단하고 거짓이다.
Result<bool> ReadParameterName(MaterialLoweringContext& context, StringView& out) noexcept {
    auto properties = context.Properties();
    if (!properties || properties.Value() == nullptr) {
        return properties ? Result<bool>::Success(false)
                          : Result<bool>::Failure(properties.Error());
    }

    auto name = properties.Value()->ReadText("parameterName");
    if (!name) {
        auto reported = ReportPropertyError(context, name.Error());
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    }

    out = name.Value();
    return Result<bool>::Success(true);
}

// constBase를 float3 상수로 낸다. 읽지 못하면 진단하고 NoIrValue다.
Result<IrValueId> ConstBase(MaterialLoweringContext& context) noexcept {
    auto properties = context.Properties();
    if (!properties || properties.Value() == nullptr) {
        return properties ? Result<IrValueId>::Success(NoIrValue)
                          : Result<IrValueId>::Failure(properties.Error());
    }

    float components[ConstBaseComponents] = {};
    auto constant = properties.Value()->OpenStruct("constBase", GeneratedType<Vec3>::Schema());
    ErrorCode error = constant ? ErrorCode::None : constant.Error();
    for (usize index = 0; error == ErrorCode::None && index < ConstBaseComponents; ++index) {
        auto component = constant.Value().ReadFloat(ConstBaseFields[index], 0.0f);
        if (component) {
            components[index] = component.Value();
        } else {
            error = component.Error();
        }
    }

    if (error != ErrorCode::None) {
        auto reported = ReportPropertyError(context, error);
        return reported ? Result<IrValueId>::Success(NoIrValue)
                        : Result<IrValueId>::Failure(reported.Error());
    }

    return context.FloatConstant(Span<const float>(components, ConstBaseComponents));
}

// 이어진 두 입력의 종류가 같은지 본다. 다르면 second 위치에 진단하고 거짓이다. attributes는 이어진
// 입력이 속성 집합인가다.
Result<bool> CheckInputPair(MaterialLoweringContext& context, StringView first, StringView second,
                            bool& attributes) noexcept {
    bool connected[2] = {};
    bool sets[2] = {};
    const StringView pins[2] = {first, second};
    for (usize index = 0; index < 2; ++index) {
        auto isConnected = context.IsConnected(pins[index]);
        auto isSet = context.InputIsAttributes(pins[index]);
        if (!isConnected || !isSet) {
            return Result<bool>::Failure(!isConnected ? isConnected.Error() : isSet.Error());
        }

        connected[index] = isConnected.Value();
        sets[index] = isSet.Value();
    }

    attributes = sets[0] || sets[1];
    if (!connected[0] || !connected[1] || sets[0] == sets[1]) {
        return Result<bool>::Success(true);
    }

    auto reported = context.Error(MaterialDiagnosticCode::TypeMismatch, second, MixedInputsMessage);
    return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
}

// 한쪽이라도 설정한 속성을 base + layer × weight로 만든다. 설정하지 않은 쪽은 기본값이다.
Result<IrValueId> AddAttributeSets(MaterialLoweringContext& context, IrValueId base,
                                   IrValueId layer, IrValueId weight) noexcept {
    SystemAllocator scratch;
    Array<MaterialAttributeEntry> baseEntries(scratch);
    Array<MaterialAttributeEntry> layerEntries(scratch);
    Array<Guid> ids(scratch);
    if (base != NoIrValue) {
        auto read = context.ReadAttributes(base, baseEntries);
        if (!read) {
            return Result<IrValueId>::Failure(read.Error());
        }
    }

    auto read = context.ReadAttributes(layer, layerEntries);
    if (!read) {
        return Result<IrValueId>::Failure(read.Error());
    }

    for (const Array<MaterialAttributeEntry>* entries : {&baseEntries, &layerEntries}) {
        if (auto collected = CollectAttributes(entries->View(), ids); !collected) {
            return Result<IrValueId>::Failure(collected.Error());
        }
    }

    LoweringValues values;
    Array<MaterialAttributeEntry> blended(scratch);
    for (const Guid& id : ids) {
        const MaterialAttributeDefinition* definition = context.FindAttribute(id);
        if (definition == nullptr || definition->type == MaterialPinType::Surface) {
            continue;
        }

        const IrValueId under =
            values.Take(context.AttributeValue(baseEntries.View(), *definition));
        const IrValueId over =
            values.Take(context.AttributeValue(layerEntries.View(), *definition));
        const IrValueId value =
            definition->type == MaterialPinType::ShadingModel
                ? values.Take(context.BlendShadingModel(under, over, weight))
                : values.Take(context.Add(under, values.Take(context.Multiply(over, weight))));
        if (values.Failed()) {
            return Result<IrValueId>::Failure(values.Failure().Error());
        }

        if (value == NoIrValue) {
            return Result<IrValueId>::Success(NoIrValue);
        }

        if (auto added = blended.TryPushBack(MaterialAttributeEntry{id, value}); !added) {
            return Result<IrValueId>::Failure(added.Error());
        }
    }

    return context.MakeAttributes(blended.View());
}

} // namespace

Result<void> ReportPropertyError(MaterialLoweringContext& context, ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory
               ? Result<void>::Failure(error)
               : context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                               UnreadablePropertiesMessage);
}

Result<void> LowerLayerWeight(MaterialLoweringContext& context) noexcept {
    StringView name;
    float previewWeight = 0.0f;
    bool attributes = false;
    auto named = ReadParameterName(context, name);
    auto preview = context.ReadFloat("previewWeight", 0.0f, previewWeight);
    auto checked = CheckInputPair(context, BasePin, LayerPin, attributes);
    if (!named || !preview || !checked) {
        return Result<void>::Failure(!named     ? named.Error()
                                     : !preview ? preview.Error()
                                                : checked.Error());
    }

    if (!named.Value() || !preview.Value() || !checked.Value()) {
        return Result<void>::Success();
    }

    auto baseConnected = context.IsConnected(BasePin);
    auto layerConnected = context.IsConnected(LayerPin);
    if (!baseConnected || !layerConnected) {
        return Result<void>::Failure(!baseConnected ? baseConnected.Error()
                                                    : layerConnected.Error());
    }

    // 속성 집합에 Base가 없으면 모든 속성이 기본값인 빈 집합이다.
    auto base = baseConnected.Value() ? context.Input(BasePin)
                : attributes          ? context.MakeAttributes({})
                                      : ConstBase(context);
    if (!base || base.Value() == NoIrValue) {
        return base ? Result<void>::Success() : Result<void>::Failure(base.Error());
    }

    IrValueId weight = NoIrValue;
    bool present = false;
    if (layerConnected.Value()) {
        auto found = context.StaticLayerWeight(name, Optional<float>(previewWeight), weight);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        present = found.Value();
    }

    if (!present) {
        return context.Output("Result", base.Value());
    }

    auto layer = context.Input(LayerPin);
    if (!layer || layer.Value() == NoIrValue || weight == NoIrValue) {
        return layer ? Result<void>::Success() : Result<void>::Failure(layer.Error());
    }

    if (attributes) {
        auto blended = AddAttributeSets(context, base.Value(), layer.Value(), weight);
        return blended ? context.Output("Result", blended.Value())
                       : Result<void>::Failure(blended.Error());
    }

    LoweringValues values;
    const IrValueId sum = values.Take(
        context.Add(base.Value(), values.Take(context.Multiply(layer.Value(), weight))));
    return values.Failed() ? values.Failure() : context.Output("Result", sum);
}

Result<void> LowerLayerSample(MaterialLoweringContext& context) noexcept {
    StringView name;
    float previewWeight = 0.0f;
    auto named = ReadParameterName(context, name);
    auto preview = context.ReadFloat("previewWeight", 0.0f, previewWeight);
    if (!named || !preview) {
        return Result<void>::Failure(!named ? named.Error() : preview.Error());
    }

    if (!named.Value() || !preview.Value()) {
        return Result<void>::Success();
    }

    IrValueId weight = NoIrValue;
    auto found = context.StaticLayerWeight(name, Optional<float>(previewWeight), weight);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (found.Value()) {
        return context.Output("Result", weight);
    }

    auto absent = context.FloatScalar(0.0f);
    return absent ? context.Output("Result", absent.Value())
                  : Result<void>::Failure(absent.Error());
}

Result<void> LowerLayerSwitch(MaterialLoweringContext& context) noexcept {
    StringView name;
    bool previewUsed = true;
    bool attributes = false;
    auto named = ReadParameterName(context, name);
    auto preview = context.ReadBool("previewUsed", true, previewUsed);
    auto checked = CheckInputPair(context, LayerUsedPin, LayerNotUsedPin, attributes);
    if (!named || !preview || !checked) {
        return Result<void>::Failure(!named     ? named.Error()
                                     : !preview ? preview.Error()
                                                : checked.Error());
    }

    if (!named.Value() || !preview.Value() || !checked.Value()) {
        return Result<void>::Success();
    }

    // weight의 값은 쓰지 않는다. layer가 있는지만 본다.
    IrValueId weight = NoIrValue;
    auto found = context.StaticLayerWeight(
        name, previewUsed ? Optional<float>(1.0f) : Optional<float>(), weight);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const StringView others[] = {found.Value() ? LayerNotUsedPin : LayerUsedPin};
    auto value = context.ChooseInput(found.Value() ? LayerUsedPin : LayerNotUsedPin, others);
    return value ? context.Output("Result", value.Value()) : Result<void>::Failure(value.Error());
}

Result<void> LowerVisibilityMask(MaterialLoweringContext& context) noexcept {
    IrValueId hole = NoIrValue;
    auto found = context.StaticLayerWeight(EngineTerrainHoleLayerName, Optional<float>(0.0f), hole);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    LoweringValues values;
    IrValueId visible = values.Take(context.FloatScalar(1.0f));
    if (found.Value()) {
        visible = values.Take(context.Subtract(visible, hole));
    }

    return values.Failed() ? values.Failure() : context.Output("Result", visible);
}

} // namespace rocks::terrain_material
