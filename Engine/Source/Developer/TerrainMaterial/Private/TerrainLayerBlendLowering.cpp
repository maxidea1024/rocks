#include "TerrainAttributeBlend.h"
#include "TerrainLoweringValues.h"
#include "TerrainNodeLowerings.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <NodeGraph/NodePropertyReader.h>
#include <TerrainMaterial/Nodes/TerrainBlendLayer.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerBlendProperties.generated.h>

// Terrain.LayerBlend의 번역이다(Docs/Design/Terrain 14.6.3절, UE
// UMaterialExpressionLandscapeLayerBlend::Compile). 없는 layer의 입력은 번역하지 않는다.
namespace rocks::terrain_material {

namespace {

using material::IrValueId;
using material::MaterialAttributeDefinition;
using material::MaterialAttributeEntry;
using material::MaterialDiagnosticCode;
using material::MaterialLoweringContext;
using material::MaterialPinType;
using material::MaxIrComponents;
using material::NoIrValue;

// 높이로 고친 weight의 아래 끝이다(UE와 같다). 0이 아니어서 모든 layer가 낮아도 나눌 수 있다.
constexpr float MinimumHeightWeight = 0.0001f;
constexpr StringView ConstLayerFields[] = {"x", "y", "z"};
constexpr usize ConstLayerComponents = sizeof(ConstLayerFields) / sizeof(ConstLayerFields[0]);
static_assert(ConstLayerComponents < MaxIrComponents, "The fourth component stays zero");

struct BlendLayer {
    explicit BlendLayer(Allocator& allocator) noexcept : attributes(allocator) {
    }

    // 노드 속성 byte를 빌린다.
    StringView name;
    TerrainLayerBlendType type = TerrainLayerBlendType::WeightBlend;
    float previewWeight = 0.0f;
    float constLayer[MaxIrComponents] = {};
    float constHeight = 0.0f;
    Name layerPin;
    Name heightPin;

    bool connected = false;
    // 이 변형에 layer가 있는가다. 거짓이면 아래는 비어 있다.
    bool present = false;
    // 칠한 weight다(HeightBlend는 높이로 고친 값).
    IrValueId weight = NoIrValue;
    // 숫자로 섞을 때의 layer 값이다.
    IrValueId value = NoIrValue;
    // 속성 집합으로 섞을 때 연결한 layer가 설정한 칸이다.
    Array<MaterialAttributeEntry> attributes;
};

Result<void> ReadBlendLayer(nodegraph::NodePropertyReader& reader, BlendLayer& out) noexcept {
    auto name = reader.ReadText("layerName");
    auto type = reader.ReadInteger("blendType", 0);
    auto preview = reader.ReadFloat("previewWeight", 0.0f);
    auto height = reader.ReadFloat("constHeightInput", 0.0f);
    auto constant = reader.OpenStruct("constLayerInput", GeneratedType<Vec3>::Schema());
    if (!name || !type || !preview || !height || !constant) {
        return Result<void>::Failure(!name      ? name.Error()
                                     : !type    ? type.Error()
                                     : !preview ? preview.Error()
                                     : !height  ? height.Error()
                                                : constant.Error());
    }

    for (usize index = 0; index < ConstLayerComponents; ++index) {
        auto component = constant.Value().ReadFloat(ConstLayerFields[index], 0.0f);
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        out.constLayer[index] = component.Value();
    }

    out.name = name.Value();
    out.type = static_cast<TerrainLayerBlendType>(type.Value());
    out.previewWeight = preview.Value();
    out.constHeight = height.Value();
    return Result<void>::Success();
}

Result<void> ReadBlendLayerList(nodegraph::NodePropertyReader& properties, Allocator& scratch,
                                Array<BlendLayer>& out) noexcept {
    auto list = properties.OpenStructArray("layers", GeneratedType<TerrainBlendLayer>::Schema());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (usize index = 0; index < list.Value().Count(); ++index) {
        auto element = list.Value().Element(index);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        BlendLayer layer(scratch);
        if (auto read = ReadBlendLayer(element.Value(), layer); !read) {
            return read;
        }

        if (auto added = out.TryPushBack(Move(layer)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// layer마다 핀을 짝짓는다. 핀 순서는 배열 순서이고 height 핀은 자기 layer 바로
// 뒤다(LayerBlendPins). 핀 수가 맞지 않으면 거짓이다: 핀을 계산하지 못했고 그 오류는 이미 진단했다.
bool AssignBlendPins(Span<const nodegraph::PinDescriptor> pins,
                     Array<BlendLayer>& layers) noexcept {
    usize next = 0;
    for (BlendLayer& layer : layers) {
        const bool height = layer.type == TerrainLayerBlendType::HeightBlend;
        if (next + (height ? 2 : 1) > pins.Size()) {
            return false;
        }

        layer.layerPin = pins[next++].key;
        if (height) {
            layer.heightPin = pins[next++].key;
        }
    }

    return next == pins.Size();
}

// 이어진 핀의 타입으로 결과가 속성 집합인지 정하고 섞인 종류를 진단한다. 없는 layer의 연결도 보므로
// 결과의 종류가 칠한 layer의 조합마다 바뀌지 않는다. 진단했으면 거짓이다.
Result<bool> CheckBlendInputs(MaterialLoweringContext& context, Array<BlendLayer>& layers,
                              bool& attributes) noexcept {
    attributes = false;
    bool valid = true;
    bool found = false;
    for (BlendLayer& layer : layers) {
        if (layer.type == TerrainLayerBlendType::HeightBlend) {
            auto height = context.DynamicInputIsAttributes(layer.heightPin);
            if (!height) {
                return height;
            }

            if (height.Value()) {
                SystemAllocator scratch;
                StringBuilder<> message(scratch);
                message << "Height input (" << layer.name << ") does not accept MaterialAttributes";
                if (auto status = message.Status(); !status) {
                    return Result<bool>::Failure(status.Error());
                }

                if (auto reported = context.Error(MaterialDiagnosticCode::TypeMismatch,
                                                  layer.heightPin, message.View());
                    !reported) {
                    return Result<bool>::Failure(reported.Error());
                }

                valid = false;
            }
        }

        auto connected = context.DynamicInputConnected(layer.layerPin);
        auto isAttributes = context.DynamicInputIsAttributes(layer.layerPin);
        if (!connected || !isAttributes) {
            return !connected ? Move(connected) : Move(isAttributes);
        }

        layer.connected = connected.Value();
        if (!layer.connected) {
            continue;
        }

        if (found && attributes != isAttributes.Value()) {
            auto reported = context.Error(MaterialDiagnosticCode::TypeMismatch, layer.layerPin,
                                          MixedInputsMessage);
            return reported ? Result<bool>::Success(false)
                            : Result<bool>::Failure(reported.Error());
        }

        found = true;
        attributes = isAttributes.Value();
    }

    return Result<bool>::Success(valid);
}

// layer의 weight를 얻고, 있으면 입력을 번역한다. HeightBlend는 weight를 높이로 고친다:
// clamp(lerp(−1, 1, weight) + height, 0.0001, 1).
Result<void> LowerBlendInputs(MaterialLoweringContext& context, BlendLayer& layer,
                              bool attributes) noexcept {
    // 미리보기 weight가 0 이하면 미리보기에는 layer가 없다.
    const Optional<float> preview =
        layer.previewWeight > 0.0f ? Optional<float>(layer.previewWeight) : Optional<float>();
    auto found = context.StaticLayerWeight(layer.name, preview, layer.weight);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    layer.present = found.Value();
    if (!layer.present) {
        return Result<void>::Success();
    }

    LoweringValues values;
    if (layer.type == TerrainLayerBlendType::HeightBlend) {
        const IrValueId height = values.Take(
            context.Coerce(values.Take(context.DynamicInput(layer.heightPin, layer.constHeight)),
                           MaterialPinType::Float1, layer.heightPin));
        const IrValueId centered =
            values.Take(context.Lerp(values.Take(context.FloatScalar(-1.0f)),
                                     values.Take(context.FloatScalar(1.0f)), layer.weight));
        layer.weight =
            values.Take(context.Clamp(values.Take(context.Add(centered, height)),
                                      values.Take(context.FloatScalar(MinimumHeightWeight)),
                                      values.Take(context.FloatScalar(1.0f))));
    }

    if (layer.connected) {
        layer.value = values.Take(context.DynamicInput(layer.layerPin));
    } else if (!attributes) {
        layer.value = values.Take(
            context.FloatConstant(Span<const float>(layer.constLayer, ConstLayerComponents)));
    }

    if (values.Failed()) {
        return values.Failure();
    }

    if (attributes && layer.connected && layer.value != NoIrValue) {
        auto read = context.ReadAttributes(layer.value, layer.attributes);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }
    }

    return Result<void>::Success();
}

// 더하는 layer들의 weight 합의 역수다. HeightBlend가 하나라도 있으면 곱한다: 높이로 고친 weight는
// 합이 1이 아니다.
Result<IrValueId> WeightScale(MaterialLoweringContext& context,
                              const Array<BlendLayer>& layers) noexcept {
    LoweringValues values;
    IrValueId sum = values.Take(context.FloatScalar(0.0f));
    for (const BlendLayer& layer : layers) {
        if (!layer.present || layer.type == TerrainLayerBlendType::AlphaBlend) {
            continue;
        }

        sum = values.Take(context.Add(sum, layer.weight));
    }

    const IrValueId scale =
        values.Take(context.Divide(values.Take(context.FloatScalar(1.0f)), sum));
    return values.Failed() ? Result<IrValueId>::Failure(values.Failure().Error())
                           : Result<IrValueId>::Success(scale);
}

// total에 value × weight(나눌 때는 value × (scale × weight))를 더한다.
IrValueId AddWeighted(MaterialLoweringContext& context, LoweringValues& values, IrValueId total,
                      IrValueId value, IrValueId weight, bool divide, IrValueId scale) noexcept {
    const IrValueId share = divide ? values.Take(context.Multiply(scale, weight)) : weight;
    return values.Take(context.Add(total, values.Take(context.Multiply(value, share))));
}

Result<IrValueId> BlendNumbers(MaterialLoweringContext& context, const Array<BlendLayer>& layers,
                               bool divide, IrValueId scale) noexcept {
    LoweringValues values;
    IrValueId total = values.Take(context.FloatScalar(0.0f));
    for (const BlendLayer& layer : layers) {
        if (layer.present && layer.type != TerrainLayerBlendType::AlphaBlend) {
            total = AddWeighted(context, values, total, layer.value, layer.weight, divide, scale);
        }
    }

    for (const BlendLayer& layer : layers) {
        if (layer.present && layer.type == TerrainLayerBlendType::AlphaBlend) {
            total = values.Take(context.Lerp(total, layer.value, layer.weight));
        }
    }

    return values.Failed() ? Result<IrValueId>::Failure(values.Failure().Error())
                           : Result<IrValueId>::Success(total);
}

// 속성 하나에서 layer의 값이다. 연결하지 않은 layer는 constLayerInput의 앞 성분이다.
Result<IrValueId> LayerAttribute(MaterialLoweringContext& context, const BlendLayer& layer,
                                 const MaterialAttributeDefinition& definition,
                                 IrValueId defaultValue) noexcept {
    if (layer.connected) {
        return context.AttributeValue(layer.attributes.View(), definition);
    }

    if (defaultValue == NoIrValue) {
        return Result<IrValueId>::Success(NoIrValue);
    }

    return context.FloatConstant(
        Span<const float>(layer.constLayer, context.TypeOf(defaultValue).components));
}

// 속성 하나를 섞는다: 기본값 + Σ (layer − 기본값) × weight, 그 위에 AlphaBlend layer.
Result<IrValueId> BlendAttribute(MaterialLoweringContext& context, const Array<BlendLayer>& layers,
                                 const MaterialAttributeDefinition& definition, bool divide,
                                 IrValueId scale) noexcept {
    LoweringValues values;
    const IrValueId defaultValue = values.Take(context.AttributeDefault(definition));
    const bool shadingModel = definition.type == MaterialPinType::ShadingModel;
    IrValueId total = defaultValue;
    for (const bool alpha : {false, true}) {
        for (const BlendLayer& layer : layers) {
            if (!layer.present || (layer.type == TerrainLayerBlendType::AlphaBlend) != alpha) {
                continue;
            }

            if (shadingModel) {
                // shading model은 섞을 수 없어 고른다. 상수는 shading model이 아니다.
                if (layer.connected) {
                    const IrValueId value =
                        values.Take(context.AttributeValue(layer.attributes.View(), definition));
                    total = values.Take(context.BlendShadingModel(total, value, layer.weight));
                }

                continue;
            }

            const IrValueId value =
                values.Take(LayerAttribute(context, layer, definition, defaultValue));
            // 같은 값으로 섞거나 차이 0을 더하는 식은 만들지 않는다. IR은 같은 상수에 같은 id를
            // 준다. layer가 설정하지 않은 속성은 기본값이라 여기서 걸러진다.
            if (value == (alpha ? total : defaultValue)) {
                continue;
            }

            if (alpha) {
                total = values.Take(context.Lerp(total, value, layer.weight));
                continue;
            }

            total = AddWeighted(context, values, total,
                                values.Take(context.Subtract(value, defaultValue)), layer.weight,
                                divide, scale);
        }
    }

    return values.Failed() ? Result<IrValueId>::Failure(values.Failure().Error())
                           : Result<IrValueId>::Success(total);
}

Result<IrValueId> BlendAttributeSets(MaterialLoweringContext& context,
                                     const Array<BlendLayer>& layers, bool divide,
                                     IrValueId scale) noexcept {
    SystemAllocator scratch;
    Array<Guid> ids(scratch);
    bool constantLayer = false;
    for (const BlendLayer& layer : layers) {
        constantLayer = constantLayer || (layer.present && !layer.connected);
        if (layer.present && layer.connected && layer.value == NoIrValue) {
            // 입력의 오류를 이미 진단했다.
            return Result<IrValueId>::Success(NoIrValue);
        }

        if (auto collected = CollectAttributes(layer.attributes.View(), ids); !collected) {
            return Result<IrValueId>::Failure(collected.Error());
        }
    }

    // 연결하지 않은 layer의 상수는 아무도 설정하지 않은 속성에도 든다(UE와 같다).
    const usize connectedCount = ids.Size();
    if (constantLayer) {
        if (auto collected = CollectConstantAttributes(ids); !collected) {
            return Result<IrValueId>::Failure(collected.Error());
        }
    }

    Array<MaterialAttributeEntry> blended(scratch);
    for (usize index = 0; index < ids.Size(); ++index) {
        const Guid id = ids[index];
        const MaterialAttributeDefinition* definition = context.FindAttribute(id);
        if (definition == nullptr || definition->type == MaterialPinType::Surface) {
            continue;
        }

        auto value = BlendAttribute(context, layers, *definition, divide, scale);
        if (!value || value.Value() == NoIrValue) {
            return value;
        }

        if (index >= connectedCount) {
            // 상수가 기본값과 같으면 설정하지 않은 채로 둔다.
            auto defaultValue = context.AttributeDefault(*definition);
            if (!defaultValue) {
                return defaultValue;
            }

            if (value.Value() == defaultValue.Value()) {
                continue;
            }
        }

        if (auto added = blended.TryPushBack(MaterialAttributeEntry{id, value.Value()}); !added) {
            return Result<IrValueId>::Failure(added.Error());
        }
    }

    return context.MakeAttributes(blended.View());
}

} // namespace

Result<void> LowerLayerBlend(MaterialLoweringContext& context) noexcept {
    auto properties = context.Properties();
    auto pins = context.DynamicPins();
    if (!properties || !pins) {
        return Result<void>::Failure(!properties ? properties.Error() : pins.Error());
    }

    if (properties.Value() == nullptr) {
        return Result<void>::Success();
    }

    SystemAllocator scratch;
    Array<BlendLayer> layers(scratch);
    if (auto read = ReadBlendLayerList(*properties.Value(), scratch, layers); !read) {
        return ReportPropertyError(context, read.Error());
    }

    if (!AssignBlendPins(pins.Value(), layers)) {
        return Result<void>::Success();
    }

    bool attributes = false;
    auto checked = CheckBlendInputs(context, layers, attributes);
    if (!checked || !checked.Value()) {
        return checked ? Result<void>::Success() : Result<void>::Failure(checked.Error());
    }

    bool divide = false;
    for (BlendLayer& layer : layers) {
        if (auto lowered = LowerBlendInputs(context, layer, attributes); !lowered) {
            return lowered;
        }

        divide = divide || (layer.present && layer.type == TerrainLayerBlendType::HeightBlend);
    }

    auto scale = divide ? WeightScale(context, layers) : Result<IrValueId>::Success(NoIrValue);
    if (!scale) {
        return Result<void>::Failure(scale.Error());
    }

    auto result = attributes ? BlendAttributeSets(context, layers, divide, scale.Value())
                             : BlendNumbers(context, layers, divide, scale.Value());
    return result ? context.Output("Result", result.Value())
                  : Result<void>::Failure(result.Error());
}

} // namespace rocks::terrain_material
