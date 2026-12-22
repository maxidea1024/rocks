#include <Core/Text/String.h>
#include <MaterialSchema/Nodes/MaterialAttributes/MaterialAttributesNodeEnums.h>

#include "DiagnosticText.h"
#include "LoweringContext.h"
#include "LoweringTable.h"
#include "ShadingModelBlend.h"

// 속성 집합 노드 lowering이다(Docs/Design/MaterialSystem 6.12절 MS2e1). 속성 집합 값은 번역기 속성
// 기록(설정된 칸만)을 가리키는 IR AttributesRef이고, 설정되지 않은 칸은 쓰는 곳이 기본값을 넣는다
// (UE INDEX_NONE).
namespace rocks::material::detail {

namespace {

// UE ShadingModel 혼합의 문턱이다(CompileShadingModelBlendFunction — Alpha ≥ 0.5면 B).
constexpr float AttributeShadingModelThreshold = 0.5f;
// Blend의 정수·Bool 선택 문턱이다(UE MIR — Alpha < 0.5면 A).
constexpr float AttributeIntegerThreshold = 0.5f;

// Make·Break 핀 키 → 속성 이름이다(UE GetExpressionInput·BuildPropertyToIOIndexMap — ClearCoat 칸은
// CustomData0·1).
struct AttributePinName {
    StringView pin;
    StringView attribute;
};

constexpr AttributePinName MakePinNames[] = {
    {"BaseColor", "BaseColor"},
    {"Metallic", "Metallic"},
    {"Specular", "Specular"},
    {"Roughness", "Roughness"},
    {"Anisotropy", "Anisotropy"},
    {"EmissiveColor", "EmissiveColor"},
    {"Opacity", "Opacity"},
    {"OpacityMask", "OpacityMask"},
    {"Normal", "Normal"},
    {"Tangent", "Tangent"},
    {"WorldPositionOffset", "WorldPositionOffset"},
    {"SubsurfaceColor", "SubsurfaceColor"},
    {"ClearCoat", "CustomData0"},
    {"ClearCoatRoughness", "CustomData1"},
    {"AmbientOcclusion", "AmbientOcclusion"},
    {"Refraction", "Refraction"},
    {"CustomizedUVs_0", "CustomizedUV0"},
    {"CustomizedUVs_1", "CustomizedUV1"},
    {"CustomizedUVs_2", "CustomizedUV2"},
    {"CustomizedUVs_3", "CustomizedUV3"},
    {"CustomizedUVs_4", "CustomizedUV4"},
    {"CustomizedUVs_5", "CustomizedUV5"},
    {"CustomizedUVs_6", "CustomizedUV6"},
    {"CustomizedUVs_7", "CustomizedUV7"},
    {"PixelDepthOffset", "PixelDepthOffset"},
    {"ShadingModel", "ShadingModel"},
    {"Displacement", "Displacement"},
};

constexpr AttributePinName BreakPinNames[] = {
    {"BaseColor", "BaseColor"},
    {"Metallic", "Metallic"},
    {"Specular", "Specular"},
    {"Roughness", "Roughness"},
    {"Anisotropy", "Anisotropy"},
    {"EmissiveColor", "EmissiveColor"},
    {"Opacity", "Opacity"},
    {"OpacityMask", "OpacityMask"},
    {"Normal", "Normal"},
    {"Tangent", "Tangent"},
    {"WorldPositionOffset", "WorldPositionOffset"},
    {"SubsurfaceColor", "SubsurfaceColor"},
    {"ClearCoat", "CustomData0"},
    {"ClearCoatRoughness", "CustomData1"},
    {"AmbientOcclusion", "AmbientOcclusion"},
    {"Refraction", "Refraction"},
    {"CustomizedUV0", "CustomizedUV0"},
    {"CustomizedUV1", "CustomizedUV1"},
    {"CustomizedUV2", "CustomizedUV2"},
    {"CustomizedUV3", "CustomizedUV3"},
    {"CustomizedUV4", "CustomizedUV4"},
    {"CustomizedUV5", "CustomizedUV5"},
    {"CustomizedUV6", "CustomizedUV6"},
    {"CustomizedUV7", "CustomizedUV7"},
    {"PixelDepthOffset", "PixelDepthOffset"},
    {"ShadingModel", "ShadingModel"},
    {"Displacement", "Displacement"},
};

// 속성 집합 입력을 읽는다. 연결이 없으면 빈 기록(entries 비움), 속성 집합이 아니면 V1이고 false다.
Result<bool> AttributesInput(LoweringContext& context, StringView key, bool required,
                             Array<MaterialAttributeEntry>& entries) noexcept {
    entries.Clear();
    auto connected = context.IsConnected(key);
    if (!connected) {
        return Result<bool>::Failure(connected.Error());
    }

    if (!connected.Value()) {
        if (required) {
            if (auto reported =
                    context.Error(MaterialDiagnosticCode::MissingInput, key, "Missing input");
                !reported) {
                return Result<bool>::Failure(reported.Error());
            }

            return Result<bool>::Success(false);
        }

        return Result<bool>::Success(true);
    }

    auto value = context.Input(key);
    if (!value) {
        return Result<bool>::Failure(value.Error());
    }

    if (value.Value() == NoIrValue) {
        return Result<bool>::Success(false);
    }

    auto copied = context.CopyAttributes(value.Value(), entries);
    if (!copied) {
        return Result<bool>::Failure(copied.Error());
    }

    if (!copied.Value()) {
        // UE MaterialShared.cpp:758–761.
        if (auto reported = context.Error(
                MaterialDiagnosticCode::TypeMismatch, key,
                "Cannot connect a non MaterialAttributes node to a MaterialAttributes pin.");
            !reported) {
            return Result<bool>::Failure(reported.Error());
        }

        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

// 칸 하나를 넣는다(같은 Guid는 덮는다).
Result<void> AttributeSet(Array<MaterialAttributeEntry>& entries, Guid id,
                          IrValueId value) noexcept {
    for (MaterialAttributeEntry& entry : entries) {
        if (entry.id == id) {
            entry.value = value;
            return Result<void>::Success();
        }
    }

    return entries.TryPushBack(MaterialAttributeEntry{id, value});
}

// UE MakeMaterialAttributes(ME:6123–6171): 연결된 핀만 칸이다.
Result<void> LowerMakeAttributes(LoweringContext& context) noexcept {
    SystemAllocator scratch;
    Array<MaterialAttributeEntry> entries(scratch);
    for (const AttributePinName& item : MakePinNames) {
        const MaterialAttributeDefinition* definition = context.FindAttributeByName(item.attribute);
        if (definition == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto connected = context.IsConnected(item.pin);
        if (!connected) {
            return Result<void>::Failure(connected.Error());
        }

        if (!connected.Value()) {
            continue;
        }

        auto value = context.Input(item.pin);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        auto fitted = context.FitAttribute(value.Value(), *definition, item.pin);
        if (!fitted) {
            return Result<void>::Failure(fitted.Error());
        }

        if (fitted.Value() == NoIrValue) {
            // 위쪽 오류 또는 타입 오류다(진단했다).
            return Result<void>::Success();
        }

        if (auto added = AttributeSet(entries, definition->id, fitted.Value()); !added) {
            return added;
        }
    }

    auto made = context.MakeAttributes(entries.View());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    return context.Output("Result", made.Value());
}

// 칸 값을 출력 핀 타입으로 맞춰 낸다.
Result<void> AttributeOutput(LoweringContext& context, Name pinName, StringView pin,
                             MaterialPinType pinType, Span<const MaterialAttributeEntry> entries,
                             const MaterialAttributeDefinition& definition) noexcept {
    auto value = context.AttributeValue(entries, definition);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    IrValueId out = value.Value();
    if (out != NoIrValue && pinType != MaterialPinType::Any &&
        pinType != MaterialPinType::ShadingModel && pinType != MaterialPinType::Surface) {
        auto coerced = context.Coerce(out, pinType, pin);
        if (!coerced) {
            return Result<void>::Failure(coerced.Error());
        }

        out = coerced.Value();
    }

    if (out == NoIrValue) {
        return Result<void>::Success();
    }

    return pin.IsEmpty() ? context.OutputByName(pinName, out) : context.Output(pin, out);
}

// UE BreakMaterialAttributes(ME:6206–6382).
Result<void> LowerBreakAttributes(LoweringContext& context) noexcept {
    SystemAllocator scratch;
    Array<MaterialAttributeEntry> entries(scratch);
    auto read = AttributesInput(context, "MaterialAttributes", true, entries);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    for (const AttributePinName& item : BreakPinNames) {
        const MaterialAttributeDefinition* definition = context.FindAttributeByName(item.attribute);
        const MaterialPinDefinition* pin = nullptr;
        for (const MaterialPinDefinition& candidate : context.Definition().pins) {
            if (candidate.key == item.pin &&
                candidate.direction == nodegraph::PinDirection::Output) {
                pin = &candidate;
            }
        }

        if (definition == nullptr || pin == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto written =
                AttributeOutput(context, Name(), item.pin, pin->type, entries.View(), *definition);
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

// Get·Set의 속성 id 목록을 읽고 검사한다(UE ME:6438–6452 — 중복·없는 속성).
Result<bool> AttributeIds(LoweringContext& context, StringView field,
                          Array<const MaterialAttributeDefinition*>& out) noexcept {
    out.Clear();
    auto properties = context.Properties();
    if (!properties || properties.Value() == nullptr) {
        return properties ? Result<bool>::Success(false)
                          : Result<bool>::Failure(properties.Error());
    }

    SystemAllocator scratch;
    Array<Guid> ids(scratch);
    if (auto read = properties.Value()->ReadGuidArray(field, ids); !read) {
        if (auto reported = context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                          "Material attribute list cannot be read");
            !reported) {
            return Result<bool>::Failure(reported.Error());
        }

        return Result<bool>::Success(false);
    }

    for (usize index = 0; index < ids.Size(); ++index) {
        for (usize other = 0; other < index; ++other) {
            if (ids[other] == ids[index]) {
                if (auto reported = context.Error(MaterialDiagnosticCode::InvalidProperty,
                                                  StringView(), "Duplicate attribute types.");
                    !reported) {
                    return Result<bool>::Failure(reported.Error());
                }

                return Result<bool>::Success(false);
            }
        }

        const MaterialAttributeDefinition* definition = context.FindAttribute(ids[index]);
        if (definition == nullptr) {
            if (auto reported = context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                              "Property type doesn't exist, needs re-mapping?");
                !reported) {
                return Result<bool>::Failure(reported.Error());
            }

            return Result<bool>::Success(false);
        }

        if (auto added = out.TryPushBack(definition); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(true);
}

// 동적 핀 중 direction 쪽만 순서대로다.
Result<bool> AttributePins(LoweringContext& context, nodegraph::PinDirection direction,
                           Array<nodegraph::PinDescriptor>& out) noexcept {
    out.Clear();
    auto pins = context.DynamicPins();
    if (!pins) {
        return Result<bool>::Failure(pins.Error());
    }

    for (const nodegraph::PinDescriptor& pin : pins.Value()) {
        if (pin.direction == direction) {
            if (auto added = out.TryPushBack(pin); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }
    }

    return Result<bool>::Success(true);
}

// UE GetMaterialAttributes(ME:6384–6640): 첫 출력은 그대로, 나머지는 칸 값·기본값이다.
Result<void> LowerGetAttributes(LoweringContext& context) noexcept {
    SystemAllocator scratch;
    Array<const MaterialAttributeDefinition*> definitions(scratch);
    auto ids = AttributeIds(context, "attributeGetTypes", definitions);
    if (!ids || !ids.Value()) {
        return ids ? Result<void>::Success() : Result<void>::Failure(ids.Error());
    }

    Array<MaterialAttributeEntry> entries(scratch);
    auto read = AttributesInput(context, "MaterialAttributes", true, entries);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    auto passthrough = context.Input("MaterialAttributes");
    if (!passthrough) {
        return Result<void>::Failure(passthrough.Error());
    }

    if (auto written = context.Output("MaterialAttributesOut", passthrough.Value()); !written) {
        return written;
    }

    Array<nodegraph::PinDescriptor> outputs(scratch);
    auto pins = AttributePins(context, nodegraph::PinDirection::Output, outputs);
    if (!pins) {
        return Result<void>::Failure(pins.Error());
    }

    for (usize index = 0; index < outputs.Size() && index < definitions.Size(); ++index) {
        const MaterialAttributeDefinition& definition = *definitions[index];
        if (auto written = AttributeOutput(context, outputs[index].key, StringView(),
                                           definition.type, entries.View(), definition);
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

// UE SetMaterialAttributes(ME:6646–7047): 입력 기록(연결 없으면 빈 기록)을 연결된 속성 입력으로
// 덮는다.
Result<void> LowerSetAttributes(LoweringContext& context) noexcept {
    SystemAllocator scratch;
    Array<const MaterialAttributeDefinition*> definitions(scratch);
    auto ids = AttributeIds(context, "attributeSetTypes", definitions);
    if (!ids || !ids.Value()) {
        return ids ? Result<void>::Success() : Result<void>::Failure(ids.Error());
    }

    Array<MaterialAttributeEntry> entries(scratch);
    auto read = AttributesInput(context, "MaterialAttributes", false, entries);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    Array<nodegraph::PinDescriptor> inputs(scratch);
    auto pins = AttributePins(context, nodegraph::PinDirection::Input, inputs);
    if (!pins) {
        return Result<void>::Failure(pins.Error());
    }

    for (usize index = 0; index < inputs.Size() && index < definitions.Size(); ++index) {
        auto value = context.DynamicInput(inputs[index].key, Optional<float>(), false);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (value.Value() == NoIrValue) {
            continue;
        }

        auto fitted = context.FitAttribute(value.Value(), *definitions[index], StringView());
        if (!fitted) {
            return Result<void>::Failure(fitted.Error());
        }

        if (fitted.Value() == NoIrValue) {
            return Result<void>::Success();
        }

        if (auto added = AttributeSet(entries, definitions[index]->id, fitted.Value()); !added) {
            return added;
        }
    }

    auto made = context.MakeAttributes(entries.View());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    return context.Output("Result", made.Value());
}

// 칸 하나의 혼합이다(UE BlendMaterialAttributes::Compile — ME:7091–7125). mode는 그 칸의 빈도에
// 맞는 방식이다. ShadingModel은 Alpha ≥ 0.5면 B, 표면은 섞지 않는다(칸 없음).
Result<IrValueId> AttributeBlend(LoweringContext& context, MaterialAttributeBlend mode,
                                 Span<const MaterialAttributeEntry> a,
                                 Span<const MaterialAttributeEntry> b, IrValueId alpha,
                                 const MaterialAttributeDefinition& definition) noexcept {
    const auto find = [&definition](Span<const MaterialAttributeEntry> entries) noexcept {
        for (const MaterialAttributeEntry& entry : entries) {
            if (entry.id == definition.id) {
                return entry.value;
            }
        }

        return NoIrValue;
    };

    if (mode == MaterialAttributeBlend::UseA) {
        return Result<IrValueId>::Success(find(a));
    }

    if (mode == MaterialAttributeBlend::UseB) {
        return Result<IrValueId>::Success(find(b));
    }

    if (definition.type == MaterialPinType::Surface) {
        return Result<IrValueId>::Success(NoIrValue);
    }

    auto x = context.AttributeValue(a, definition);
    auto y = context.AttributeValue(b, definition);
    if (!x || !y) {
        return !x ? Move(x) : Move(y);
    }

    // 같은 값이면 Alpha를 보기 전에 그 값이다(UE ME:7108–7112 — Alpha가 없어도 칸이 남는다).
    if (x.Value() == y.Value() || x.Value() == NoIrValue || y.Value() == NoIrValue) {
        return x;
    }

    if (alpha == NoIrValue) {
        return Result<IrValueId>::Success(NoIrValue);
    }

    if (definition.type == MaterialPinType::ShadingModel) {
        return BlendShadingModelValue(context, x.Value(), y.Value(), alpha);
    }

    return context.Ternary(IrOp::Lerp, x.Value(), y.Value(), alpha, NumberRule::FloatOnly);
}

// a·b 어느 쪽에든 있는 칸마다 혼합한다. vertexWpoOnly면 정점 방식은 WPO만이다(UE MIR
// BlendAggregate — 고전 BlendAttributes는 정의 빈도).
Result<IrValueId> BlendRecords(LoweringContext& context, MaterialAttributeBlend pixelMode,
                               MaterialAttributeBlend vertexMode,
                               Span<const MaterialAttributeEntry> a,
                               Span<const MaterialAttributeEntry> b, IrValueId alpha,
                               bool vertexWpoOnly) noexcept {
    SystemAllocator scratch;
    Array<MaterialAttributeEntry> merged(scratch);
    const Span<const MaterialAttributeEntry> sides[] = {a, b};
    for (Span<const MaterialAttributeEntry> side : sides) {
        for (const MaterialAttributeEntry& entry : side) {
            bool seen = false;
            for (const MaterialAttributeEntry& item : merged) {
                seen = seen || item.id == entry.id;
            }

            if (seen) {
                continue;
            }

            const MaterialAttributeDefinition* definition = context.FindAttribute(entry.id);
            if (definition == nullptr) {
                return Result<IrValueId>::Failure(ErrorCode::InvalidArgument);
            }

            const bool vertex = vertexWpoOnly
                                    ? definition->name == StringView("WorldPositionOffset")
                                    : definition->frequency == MaterialVertexStage;
            auto blended =
                AttributeBlend(context, vertex ? vertexMode : pixelMode, a, b, alpha, *definition);
            if (!blended) {
                return blended;
            }

            if (auto added = merged.TryPushBack(MaterialAttributeEntry{entry.id, blended.Value()});
                !added) {
                return Result<IrValueId>::Failure(added.Error());
            }
        }
    }

    return context.MakeAttributes(merged.View());
}

// 정수 속성(열거) 하나를 읽는다.
Result<bool> AttributeEnum(LoweringContext& context, StringView field, int64& out) noexcept {
    return context.ReadInteger(field, out, out);
}

// UE BlendMaterialAttributes(ME:7049–7140).
Result<void> LowerBlendAttributes(LoweringContext& context) noexcept {
    int64 pixel = static_cast<int64>(MaterialAttributeBlend::Blend);
    int64 vertex = static_cast<int64>(MaterialAttributeBlend::Blend);
    auto pixelRead = AttributeEnum(context, "pixelAttributeBlendType", pixel);
    auto vertexRead = AttributeEnum(context, "vertexAttributeBlendType", vertex);
    if (!pixelRead || !vertexRead) {
        return Result<void>::Failure(!pixelRead ? pixelRead.Error() : vertexRead.Error());
    }

    if (!pixelRead.Value() || !vertexRead.Value()) {
        return Result<void>::Success();
    }

    SystemAllocator scratch;
    Array<MaterialAttributeEntry> a(scratch);
    Array<MaterialAttributeEntry> b(scratch);
    auto readA = AttributesInput(context, "A", false, a);
    auto readB = AttributesInput(context, "B", false, b);
    if (!readA || !readB) {
        return Result<void>::Failure(!readA ? readA.Error() : readB.Error());
    }

    if (!readA.Value() || !readB.Value()) {
        return Result<void>::Success();
    }

    // Alpha가 연결되지 않으면 Blend 칸은 없음이다(UE Lerp INDEX_NONE).
    auto alphaConnected = context.IsConnected("Alpha");
    if (!alphaConnected) {
        return Result<void>::Failure(alphaConnected.Error());
    }

    IrValueId alpha = NoIrValue;
    if (alphaConnected.Value()) {
        auto value = context.Input("Alpha");
        if (!value || value.Value() == NoIrValue) {
            return value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        }

        auto coerced = context.CoerceToWidth(value.Value(), 1, "Alpha");
        if (!coerced || coerced.Value() == NoIrValue) {
            return coerced ? Result<void>::Success() : Result<void>::Failure(coerced.Error());
        }

        alpha = coerced.Value();
    }

    auto blended =
        BlendRecords(context, static_cast<MaterialAttributeBlend>(pixel),
                     static_cast<MaterialAttributeBlend>(vertex), a.View(), b.View(), alpha, false);
    if (!blended) {
        return Result<void>::Failure(blended.Error());
    }

    return context.Output("Result", blended.Value());
}

// 타입 이름이다(Blend 문구).
StringView AttributeTypeName(IrType type) noexcept {
    if (type.IsSurface()) {
        return "Surface";
    }

    return LoweringTypeName(type);
}

// 값 둘의 혼합이다(UE MIR Blend·BlendAggregate — MIR:3816–3901). 속성 집합은 칸마다(정점 방식은
// WPO만), 사용자 aggregate는 칸마다 pixel 방식으로 재귀하고(6.12절 개정 88), 수는 lerp·선택이다.
// 형이 맞지 않으면 진단하고 NoIrValue다.
Result<IrValueId> BlendValues(LoweringContext& context, LayerBlendMode pixel, LayerBlendMode vertex,
                              IrValueId first, IrValueId second, IrValueId alpha) noexcept {
    if (first == NoIrValue && second == NoIrValue) {
        return Result<IrValueId>::Success(NoIrValue);
    }

    // 한쪽만 없으면(표면처럼 기본값이 없는 형) 아래 불투명 오류다.
    const IrType a = first != NoIrValue ? context.TypeOf(first) : IrFloat(1);
    const IrType b = second != NoIrValue ? context.TypeOf(second) : IrFloat(1);
    SystemAllocator scratch;
    if (a.IsAttributes() && b.IsAttributes()) {
        Array<MaterialAttributeEntry> left(scratch);
        Array<MaterialAttributeEntry> right(scratch);
        auto copiedA = context.CopyAttributes(first, left);
        auto copiedB = context.CopyAttributes(second, right);
        if (!copiedA || !copiedB) {
            return Result<IrValueId>::Failure(!copiedA ? copiedA.Error() : copiedB.Error());
        }

        return BlendRecords(context, static_cast<MaterialAttributeBlend>(pixel),
                            static_cast<MaterialAttributeBlend>(vertex), left.View(), right.View(),
                            alpha, true);
    }

    if (a.IsAggregate() || b.IsAggregate()) {
        Array<IrValueId> left(scratch);
        Array<IrValueId> right(scratch);
        uint32 leftLayout = NoAggregateLayout;
        uint32 rightLayout = NoAggregateLayout;
        auto copiedA = context.CopyAggregate(first, leftLayout, left);
        auto copiedB = context.CopyAggregate(second, rightLayout, right);
        if (!copiedA || !copiedB) {
            return Result<IrValueId>::Failure(!copiedA ? copiedA.Error() : copiedB.Error());
        }

        if (!copiedA.Value() || !copiedB.Value() || leftLayout != rightLayout) {
            String message(scratch);
            const DiagnosticTextPart parts[] = {
                DiagnosticWord("Cannot blend values of type '"),
                DiagnosticWord(context.ValueTypeName(first)), DiagnosticWord("' and '"),
                DiagnosticWord(context.ValueTypeName(second)), DiagnosticWord("'.")};
            if (auto appended = AppendDiagnosticText(message, parts); !appended) {
                return Result<IrValueId>::Failure(appended.Error());
            }

            if (auto reported = context.Error(MaterialDiagnosticCode::TypeMismatch, StringView(),
                                              message.View());
                !reported) {
                return Result<IrValueId>::Failure(reported.Error());
            }

            return Result<IrValueId>::Success(NoIrValue);
        }

        // 사용자 aggregate 칸은 늘 pixel 방식이다(UE BlendAggregate — 정점 방식은
        // MaterialAttributes의 WPO만).
        Array<IrValueId> blended(scratch);
        for (usize index = 0; index < left.Size(); ++index) {
            IrValueId value = left[index];
            if (pixel == LayerBlendMode::UseB) {
                value = right[index];
            } else if (pixel == LayerBlendMode::Blend) {
                auto mixed = BlendValues(context, pixel, vertex, left[index], right[index], alpha);
                if (!mixed || mixed.Value() == NoIrValue) {
                    return mixed;
                }

                value = mixed.Value();
            }

            if (auto added = blended.TryPushBack(value); !added) {
                return Result<IrValueId>::Failure(added.Error());
            }
        }

        return context.MakeAggregate(leftLayout, blended.View());
    }

    if (a.IsOpaque() || b.IsOpaque() || first == NoIrValue || second == NoIrValue) {
        String message(scratch);
        const StringView parts[] = {"Cannot blend values of type '",
                                    AttributeTypeName(a.IsOpaque() ? a : b), "'."};
        for (StringView part : parts) {
            if (auto appended = message.TryAppend(part); !appended) {
                return Result<IrValueId>::Failure(appended.Error());
            }
        }

        if (auto reported =
                context.Error(MaterialDiagnosticCode::TypeMismatch, StringView(), message.View());
            !reported) {
            return Result<IrValueId>::Failure(reported.Error());
        }

        return Result<IrValueId>::Success(NoIrValue);
    }

    const IrValueId pair[] = {first, second};
    auto common = context.CommonType(Span<const IrValueId>(pair, 2), NumberRule::Equality);
    if (!common || !common.Value()) {
        return common ? Result<IrValueId>::Success(NoIrValue)
                      : Result<IrValueId>::Failure(common.Error());
    }

    const IrType type = common.Value().Value();
    auto x = context.Cast(first, type);
    auto y = context.Cast(second, type);
    if (!x || !y) {
        return !x ? Move(x) : Move(y);
    }

    if (type.scalar == IrScalar::Float || type.scalar == IrScalar::Double) {
        return context.Ternary(IrOp::Lerp, x.Value(), y.Value(), alpha, NumberRule::Arithmetic);
    }

    // 정수·Bool은 Alpha < 0.5면 A다.
    auto threshold = context.FloatScalar(AttributeIntegerThreshold);
    if (!threshold) {
        return threshold;
    }

    auto condition =
        context.Binary(IrOp::LessThan, alpha, threshold.Value(), NumberRule::FloatOnly);
    if (!condition) {
        return condition;
    }

    return context.Select(condition.Value(), x.Value(), y.Value());
}

// UE Blend(MIR:3857–3989 — NewMaterialTranslator 전용, MD10).
Result<void> LowerBlend(LoweringContext& context) noexcept {
    int64 pixel = static_cast<int64>(LayerBlendMode::Blend);
    int64 vertex = static_cast<int64>(LayerBlendMode::Blend);
    auto pixelRead = AttributeEnum(context, "pixelAttributesBlendMode", pixel);
    auto vertexRead = AttributeEnum(context, "vertexAttributesBlendMode", vertex);
    if (!pixelRead || !vertexRead) {
        return Result<void>::Failure(!pixelRead ? pixelRead.Error() : vertexRead.Error());
    }

    if (!pixelRead.Value() || !vertexRead.Value()) {
        return Result<void>::Success();
    }

    auto aConnected = context.IsConnected("A");
    auto bConnected = context.IsConnected("B");
    if (!aConnected || !bConnected) {
        return Result<void>::Failure(!aConnected ? aConnected.Error() : bConnected.Error());
    }

    if (!aConnected.Value() && !bConnected.Value()) {
        return context.Error(MaterialDiagnosticCode::MissingInput, StringView(),
                             "No input value provided.");
    }

    IrValueId sides[2] = {NoIrValue, NoIrValue};
    const StringView keys[] = {"A", "B"};
    const bool connected[] = {aConnected.Value(), bConnected.Value()};
    for (usize index = 0; index < 2; ++index) {
        if (!connected[index]) {
            continue;
        }

        auto value = context.Input(keys[index]);
        if (!value || value.Value() == NoIrValue) {
            return value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        }

        sides[index] = value.Value();
    }

    // 한쪽이 없으면 다른 쪽 타입의 기본 상수(0 — 속성 집합은 빈 기록)다.
    for (usize index = 0; index < 2; ++index) {
        if (sides[index] != NoIrValue) {
            continue;
        }

        const IrType other = context.TypeOf(sides[1 - index]);
        Result<IrValueId> fallback = Result<IrValueId>::Success(NoIrValue);
        if (other.IsAttributes()) {
            fallback = context.MakeAttributes({});
        } else if (other.IsAggregate()) {
            // 사용자 aggregate는 그 기본값 기록이다(UE ConstantDefault — 6.12절 개정 88).
            SystemAllocator scratch;
            Array<IrValueId> slots(scratch);
            uint32 layout = NoAggregateLayout;
            auto copied = context.CopyAggregate(sides[1 - index], layout, slots);
            if (!copied) {
                return Result<void>::Failure(copied.Error());
            }

            fallback = copied.Value() ? context.AggregateDefault(layout)
                                      : Result<IrValueId>::Success(NoIrValue);
            if (fallback && fallback.Value() == NoIrValue) {
                // 기본값 만들기가 이미 진단했다.
                return Result<void>::Success();
            }
        } else if (!other.IsOpaque()) {
            fallback = context.Zero(other);
        }
        if (!fallback) {
            return Result<void>::Failure(fallback.Error());
        }

        sides[index] = fallback.Value();
    }

    auto alphaValue = context.Input("Alpha");
    if (!alphaValue) {
        return Result<void>::Failure(alphaValue.Error());
    }

    IrValueId alpha = alphaValue.Value();
    if (alpha == NoIrValue) {
        auto zero = context.FloatScalar(0.0f);
        if (!zero) {
            return Result<void>::Failure(zero.Error());
        }

        alpha = zero.Value();
    } else {
        auto coerced = context.CoerceToWidth(alpha, 1, "Alpha");
        if (!coerced || coerced.Value() == NoIrValue) {
            return coerced ? Result<void>::Success() : Result<void>::Failure(coerced.Error());
        }

        alpha = coerced.Value();
    }

    auto blended = BlendValues(context, static_cast<LayerBlendMode>(pixel),
                               static_cast<LayerBlendMode>(vertex), sides[0], sides[1], alpha);
    if (!blended || blended.Value() == NoIrValue) {
        return blended ? Result<void>::Success() : Result<void>::Failure(blended.Error());
    }

    return context.Output("Result", blended.Value());
}

// UE Aggregate의 UserDefined 종류다(MIR:3919–3957, 6.12절 개정 88).
Result<void> LowerUserAggregate(LoweringContext& context) noexcept {
    Guid asset;
    auto read = context.ReadAssetReference("userAggregate", asset);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    if (asset == Guid{}) {
        return context.Error(MaterialDiagnosticCode::MissingInput, StringView(),
                             "Unspecified material aggregate.");
    }

    auto resolved = context.ResolveAggregate(asset);
    if (!resolved || resolved.Value() == NoAggregateLayout) {
        return resolved ? Result<void>::Success() : Result<void>::Failure(resolved.Error());
    }

    const uint32 layout = resolved.Value();
    SystemAllocator scratch;
    Array<IrValueId> values(scratch);
    auto connected = context.IsConnected("PrototypeInput");
    if (!connected) {
        return Result<void>::Failure(connected.Error());
    }

    IrValueId prototype = NoIrValue;
    if (connected.Value()) {
        auto value = context.Input("PrototypeInput");
        if (!value || value.Value() == NoIrValue) {
            return value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        }

        uint32 prototypeLayout = NoAggregateLayout;
        auto copied = context.CopyAggregate(value.Value(), prototypeLayout, values);
        if (!copied) {
            return Result<void>::Failure(copied.Error());
        }

        if (!copied.Value() || prototypeLayout != layout) {
            // UE CheckIsAggregate 문구다.
            String message(scratch);
            const DiagnosticTextPart mismatch[] = {
                DiagnosticWord("Expected a value of aggregate type '"),
                DiagnosticWord(context.AggregateLayoutAt(layout).name),
                DiagnosticWord("', got a value of aggregate type '"),
                DiagnosticWord(context.ValueTypeName(value.Value())), DiagnosticWord("' instead.")};
            const DiagnosticTextPart notAggregate[] = {
                DiagnosticWord("Expected an aggregate value, got a '"),
                DiagnosticWord(context.ValueTypeName(value.Value())), DiagnosticWord("' instead.")};
            auto appended = copied.Value() ? AppendDiagnosticText(message, mismatch)
                                           : AppendDiagnosticText(message, notAggregate);
            if (!appended) {
                return appended;
            }

            return context.Error(MaterialDiagnosticCode::TypeMismatch, "PrototypeInput",
                                 message.View());
        }

        prototype = value.Value();
    } else {
        const uint32 count = context.AggregateLayoutAt(layout).slotCount;
        for (uint32 index = 0; index < count; ++index) {
            auto value = context.AggregateSlotDefault(context.AggregateSlotAt(layout, index));
            if (!value || value.Value() == NoIrValue) {
                return value ? Result<void>::Success() : Result<void>::Failure(value.Error());
            }

            if (auto added = values.TryPushBack(value.Value()); !added) {
                return added;
            }
        }
    }

    auto pins = context.DynamicPins();
    if (!pins) {
        return Result<void>::Failure(pins.Error());
    }

    // 동적 입력은 칸 이름이다(19.13절 — 키 = 이름). 출력은 같은 순서의 입력 칸이다.
    Array<uint32> pinSlots(scratch);
    bool assigned = false;
    const uint32 count = context.AggregateLayoutAt(layout).slotCount;
    for (const nodegraph::PinDescriptor& pin : pins.Value()) {
        if (pin.direction != nodegraph::PinDirection::Input) {
            continue;
        }

        auto name = context.Names().Acquire(pin.key);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        uint32 slot = count;
        for (uint32 index = 0; index < count; ++index) {
            if (SameAggregateSlotName(context.AggregateSlotAt(layout, index).name,
                                      name.Value().View())) {
                slot = index;
                break;
            }
        }

        if (slot == count) {
            String message(scratch);
            const DiagnosticTextPart parts[] = {
                DiagnosticWord("Unknown material aggregate attribute '"),
                DiagnosticWord(name.Value().View()), DiagnosticWord("'")};
            if (auto appended = AppendDiagnosticText(message, parts); !appended) {
                return appended;
            }

            return context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                 message.View());
        }

        auto value = context.DynamicInput(pin.key, Optional<float>(), false);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (value.Value() != NoIrValue) {
            auto fitted = context.FitAggregateSlot(
                value.Value(), context.AggregateSlotAt(layout, slot), StringView());
            if (!fitted || fitted.Value() == NoIrValue) {
                return fitted ? Result<void>::Success() : Result<void>::Failure(fitted.Error());
            }

            values[slot] = fitted.Value();
            assigned = true;
        }

        if (auto added = pinSlots.TryPushBack(slot); !added) {
            return added;
        }
    }

    // 덮을 칸이 없으면 Prototype 그대로다(UE Aggregate no-op).
    IrValueId result = prototype;
    if (prototype == NoIrValue || assigned) {
        auto made = context.MakeAggregate(layout, values.View());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        result = made.Value();
    }

    if (auto written = context.Output("Result", result); !written) {
        return written;
    }

    usize output = 0;
    for (const nodegraph::PinDescriptor& pin : pins.Value()) {
        if (pin.direction != nodegraph::PinDirection::Output || output >= pinSlots.Size()) {
            continue;
        }

        if (auto written = context.OutputByName(pin.key, values[pinSlots[output++]]); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

// UE Aggregate(MaterialAttributes 종류 — MIR:3919–3955).
Result<void> LowerAggregate(LoweringContext& context) noexcept {
    int64 kind = static_cast<int64>(AggregateKind::MaterialAttributes);
    auto kindRead = AttributeEnum(context, "kind", kind);
    if (!kindRead || !kindRead.Value()) {
        return kindRead ? Result<void>::Success() : Result<void>::Failure(kindRead.Error());
    }

    if (kind != static_cast<int64>(AggregateKind::MaterialAttributes)) {
        return LowerUserAggregate(context);
    }

    SystemAllocator scratch;
    Array<MaterialAttributeEntry> entries(scratch);
    auto read = AttributesInput(context, "PrototypeInput", false, entries);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    auto pins = context.DynamicPins();
    if (!pins) {
        return Result<void>::Failure(pins.Error());
    }

    // 동적 입력은 속성 이름(19.13절 — 키 = 이름)이다.
    Array<const MaterialAttributeDefinition*> definitions(scratch);
    for (const nodegraph::PinDescriptor& pin : pins.Value()) {
        if (pin.direction != nodegraph::PinDirection::Input) {
            continue;
        }

        auto found = context.FindAttributeByKey(pin.key);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        const MaterialAttributeDefinition* definition = found.Value();
        if (definition == nullptr) {
            auto name = context.Names().Acquire(pin.key);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            SystemAllocator scratch;
            String message(scratch);
            const StringView parts[] = {"Unknown material attribute '", name.Value().View(), "'"};
            for (StringView part : parts) {
                if (auto appended = message.TryAppend(part); !appended) {
                    return appended;
                }
            }

            return context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                 message.View());
        }

        auto value = context.DynamicInput(pin.key, Optional<float>(), false);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (value.Value() != NoIrValue) {
            auto fitted = context.FitAttribute(value.Value(), *definition, StringView());
            if (!fitted || fitted.Value() == NoIrValue) {
                return fitted ? Result<void>::Success() : Result<void>::Failure(fitted.Error());
            }

            if (auto added = AttributeSet(entries, definition->id, fitted.Value()); !added) {
                return added;
            }
        }

        if (auto added = definitions.TryPushBack(definition); !added) {
            return added;
        }
    }

    auto made = context.MakeAttributes(entries.View());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto written = context.Output("Result", made.Value()); !written) {
        return written;
    }

    usize output = 0;
    for (const nodegraph::PinDescriptor& pin : pins.Value()) {
        if (pin.direction != nodegraph::PinDirection::Output || output >= definitions.Size()) {
            continue;
        }

        const MaterialAttributeDefinition& definition = *definitions[output++];
        if (auto written = AttributeOutput(context, pin.key, StringView(), definition.type,
                                           entries.View(), definition);
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

constexpr LoweringEntry AttributeEntries[] = {
    {"Material.MakeAttributes", &LowerMakeAttributes},
    {"Material.BreakAttributes", &LowerBreakAttributes},
    {"Material.GetAttributes", &LowerGetAttributes},
    {"Material.SetAttributes", &LowerSetAttributes},
    {"Material.BlendAttributes", &LowerBlendAttributes},
    {"Material.Blend", &LowerBlend},
    {"Material.Aggregate", &LowerAggregate},
};

} // namespace

// ShadingModelBlend.h다.
Result<IrValueId> BlendShadingModelValue(LoweringContext& context, IrValueId base, IrValueId layer,
                                         IrValueId weight) noexcept {
    auto threshold = context.FloatScalar(AttributeShadingModelThreshold);
    if (!threshold) {
        return threshold;
    }

    auto condition =
        context.Binary(IrOp::GreaterThanOrEquals, weight, threshold.Value(), NumberRule::FloatOnly);
    if (!condition) {
        return condition;
    }

    return context.Select(condition.Value(), layer, base);
}

Span<const LoweringEntry> AttributeLowerings() noexcept {
    return AttributeEntries;
}

} // namespace rocks::material::detail
