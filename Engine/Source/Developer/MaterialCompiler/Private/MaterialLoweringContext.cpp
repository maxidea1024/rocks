#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <MaterialCompiler/MaterialLoweringContext.h>

#include "Translation/CoordinateValues.h"
#include "Translation/LayerWeightValue.h"
#include "Translation/LoweringContext.h"
#include "Translation/MathValues.h"
#include "Translation/ShadingModelBlend.h"

// 공개 lowering 문맥이다(Docs/Design/Terrain 14.6.1절). 엔진 노드가 쓰는 비공개 문맥과 값 함수에
// 넘긴다.
namespace rocks::material {

Result<nodegraph::NodePropertyReader*> MaterialLoweringContext::Properties() noexcept {
    return context_.Properties();
}

Result<bool> MaterialLoweringContext::ReadFloat(StringView field, float fallback,
                                                float& out) noexcept {
    return context_.ReadFloat(field, fallback, out);
}

Result<bool> MaterialLoweringContext::ReadInteger(StringView field, int64 fallback,
                                                  int64& out) noexcept {
    return context_.ReadInteger(field, fallback, out);
}

Result<bool> MaterialLoweringContext::ReadBool(StringView field, bool fallback,
                                               bool& out) noexcept {
    return context_.ReadBool(field, fallback, out);
}

Result<bool> MaterialLoweringContext::ReadColor(StringView field,
                                                float (&out)[MaxIrComponents]) noexcept {
    return context_.ReadColor(field, out);
}

Result<bool> MaterialLoweringContext::ReadGuid(StringView field, Guid& out) noexcept {
    return context_.ReadGuid(field, out);
}

Result<bool> MaterialLoweringContext::ReadAssetReference(StringView field, Guid& out) noexcept {
    return context_.ReadAssetReference(field, out);
}

Result<IrValueId> MaterialLoweringContext::Input(StringView pin) noexcept {
    return context_.Input(pin);
}

Result<bool> MaterialLoweringContext::IsConnected(StringView pin) noexcept {
    return context_.IsConnected(pin);
}

Result<bool> MaterialLoweringContext::InputIsAttributes(StringView pin) noexcept {
    auto name = context_.Names().TryIntern(pin);
    return name ? context_.InputIsAttributes(name.Value()) : Result<bool>::Failure(name.Error());
}

Result<Span<const nodegraph::PinDescriptor>> MaterialLoweringContext::DynamicPins() noexcept {
    return context_.DynamicPins();
}

Result<IrValueId> MaterialLoweringContext::DynamicInput(Name pin, Optional<float> fallback,
                                                        bool required) noexcept {
    return context_.DynamicInput(pin, fallback, required);
}

Result<bool> MaterialLoweringContext::DynamicInputConnected(Name pin) noexcept {
    return Result<bool>::Success(context_.HasConnection(pin));
}

Result<bool> MaterialLoweringContext::DynamicInputIsAttributes(Name pin) noexcept {
    return context_.InputIsAttributes(pin);
}

Result<IrValueId> MaterialLoweringContext::ChooseInput(StringView chosen,
                                                       Span<const StringView> others) noexcept {
    if (!context_.AllStaticBranches()) {
        return context_.Input(chosen);
    }

    auto name = context_.Names().TryIntern(chosen);
    if (!name) {
        return Result<IrValueId>::Failure(name.Error());
    }

    SystemAllocator scratch;
    Array<Name> names(scratch);
    for (StringView other : others) {
        auto otherName = context_.Names().TryIntern(other);
        if (!otherName) {
            return Result<IrValueId>::Failure(otherName.Error());
        }

        if (auto added = names.TryPushBack(otherName.Value()); !added) {
            return Result<IrValueId>::Failure(added.Error());
        }
    }

    return context_.ChooseStaticInput(name.Value(), names.View());
}

Result<IrValueId> MaterialLoweringContext::ChooseInput(Name chosen,
                                                       Span<const Name> others) noexcept {
    return context_.AllStaticBranches() ? context_.ChooseStaticInput(chosen, others)
                                        : context_.DynamicInput(chosen, Optional<float>(), false);
}

Result<void> MaterialLoweringContext::Output(StringView pin, IrValueId value) noexcept {
    return context_.Output(pin, value);
}

Result<void> MaterialLoweringContext::OutputByName(Name pin, IrValueId value) noexcept {
    return context_.OutputByName(pin, value);
}

Result<void> MaterialLoweringContext::Error(MaterialDiagnosticCode code, StringView pin,
                                            StringView message) noexcept {
    return context_.Error(code, pin, message);
}

Result<void> MaterialLoweringContext::Error(MaterialDiagnosticCode code, Name pin,
                                            StringView message) noexcept {
    return context_.ReportAt(nodegraph::GraphDiagnosticSeverity::Error, code, pin, message);
}

Result<void> MaterialLoweringContext::Warning(MaterialDiagnosticCode code, StringView pin,
                                              StringView message) noexcept {
    return context_.Warning(code, pin, message);
}

Result<void> MaterialLoweringContext::Warning(MaterialDiagnosticCode code, Name pin,
                                              StringView message) noexcept {
    return context_.ReportAt(nodegraph::GraphDiagnosticSeverity::Warning, code, pin, message);
}

Result<IrValueId> MaterialLoweringContext::FloatConstant(Span<const float> components) noexcept {
    return context_.FloatConstant(components, StringView());
}

Result<IrValueId> MaterialLoweringContext::FloatScalar(float value) noexcept {
    return context_.FloatConstant(Span<const float>(&value, 1), StringView());
}

Result<IrValueId> MaterialLoweringContext::Zero(IrType type) noexcept {
    return context_.Zero(type);
}

IrType MaterialLoweringContext::TypeOf(IrValueId value) const noexcept {
    return context_.TypeOf(value);
}

Result<IrValueId> MaterialLoweringContext::Convert(IrValueId value, IrScalar scalar) noexcept {
    return context_.Convert(value, scalar);
}

Result<IrValueId> MaterialLoweringContext::Splat(IrValueId value, uint8 components) noexcept {
    return context_.Splat(value, components);
}

Result<IrValueId> MaterialLoweringContext::Swizzle(IrValueId value,
                                                   Span<const uint8> components) noexcept {
    return context_.Swizzle(value, components);
}

Result<IrValueId> MaterialLoweringContext::Append(IrValueId left, IrValueId right) noexcept {
    return detail::AppendValue(context_, left, right);
}

Result<IrValueId> MaterialLoweringContext::Coerce(IrValueId value, MaterialPinType type,
                                                  StringView pin) noexcept {
    return context_.Coerce(value, type, pin);
}

Result<IrValueId> MaterialLoweringContext::Coerce(IrValueId value, MaterialPinType type,
                                                  Name pin) noexcept {
    auto text = context_.Names().Acquire(pin);
    return text ? context_.Coerce(value, type, text.Value().View())
                : Result<IrValueId>::Failure(text.Error());
}

Result<IrValueId> MaterialLoweringContext::Add(IrValueId left, IrValueId right) noexcept {
    return context_.Binary(IrOp::Add, left, right, detail::NumberRule::Arithmetic);
}

Result<IrValueId> MaterialLoweringContext::Subtract(IrValueId left, IrValueId right) noexcept {
    return context_.Binary(IrOp::Subtract, left, right, detail::NumberRule::Arithmetic);
}

Result<IrValueId> MaterialLoweringContext::Multiply(IrValueId left, IrValueId right) noexcept {
    return context_.Binary(IrOp::Multiply, left, right, detail::NumberRule::Arithmetic);
}

Result<IrValueId> MaterialLoweringContext::Divide(IrValueId left, IrValueId right) noexcept {
    return context_.Binary(IrOp::Divide, left, right, detail::NumberRule::Arithmetic);
}

Result<IrValueId> MaterialLoweringContext::Min(IrValueId left, IrValueId right) noexcept {
    return context_.Binary(IrOp::Min, left, right, detail::NumberRule::Arithmetic);
}

Result<IrValueId> MaterialLoweringContext::Max(IrValueId left, IrValueId right) noexcept {
    return context_.Binary(IrOp::Max, left, right, detail::NumberRule::Arithmetic);
}

Result<IrValueId> MaterialLoweringContext::Dot(IrValueId left, IrValueId right) noexcept {
    return detail::DotValue(context_, left, right);
}

Result<IrValueId> MaterialLoweringContext::Clamp(IrValueId value, IrValueId low,
                                                 IrValueId high) noexcept {
    return detail::ClampValue(context_, value, low, high, detail::ClampPins());
}

Result<IrValueId> MaterialLoweringContext::Lerp(IrValueId a, IrValueId b,
                                                IrValueId alpha) noexcept {
    return detail::LerpValue(context_, a, b, alpha);
}

Result<IrValueId> MaterialLoweringContext::Select(IrValueId condition, IrValueId whenTrue,
                                                  IrValueId whenFalse) noexcept {
    return context_.Select(condition, whenTrue, whenFalse);
}

Result<IrValueId> MaterialLoweringContext::TextureCoordinate(int64 index) noexcept {
    return detail::TextureCoordinateValue(context_, index);
}

Result<IrValueId> MaterialLoweringContext::WeightmapTextureCoordinate() noexcept {
    // TextureCoordinate(3)과 같이 표시한다.
    context_.NoteTexCoordManipulation();
    return detail::WeightmapTextureCoordinateValue(context_);
}

Result<bool> MaterialLoweringContext::StaticLayerWeight(StringView layerName,
                                                        Optional<float> previewWeight,
                                                        IrValueId& out) noexcept {
    return detail::StaticLayerWeightValue(context_, layerName, previewWeight, out);
}

const MaterialAttributeDefinition* MaterialLoweringContext::FindAttribute(Guid id) const noexcept {
    return context_.FindAttribute(id);
}

bool MaterialLoweringContext::IsAttributes(IrValueId value) const noexcept {
    return value != NoIrValue && context_.TypeOf(value).IsAttributes();
}

Result<IrValueId>
MaterialLoweringContext::MakeAttributes(Span<const MaterialAttributeEntry> entries) noexcept {
    return context_.MakeAttributes(entries);
}

Result<bool> MaterialLoweringContext::ReadAttributes(IrValueId value,
                                                     Array<MaterialAttributeEntry>& out) noexcept {
    out.Clear();
    return value == NoIrValue ? Result<bool>::Success(false) : context_.CopyAttributes(value, out);
}

Result<IrValueId>
MaterialLoweringContext::AttributeValue(Span<const MaterialAttributeEntry> entries,
                                        const MaterialAttributeDefinition& definition) noexcept {
    return context_.AttributeValue(entries, definition);
}

Result<IrValueId>
MaterialLoweringContext::AttributeDefault(const MaterialAttributeDefinition& definition) noexcept {
    return context_.AttributeDefault(definition);
}

Result<IrValueId> MaterialLoweringContext::FitAttribute(
    IrValueId value, const MaterialAttributeDefinition& definition, StringView pin) noexcept {
    return context_.FitAttribute(value, definition, pin);
}

Result<IrValueId> MaterialLoweringContext::FitAttribute(
    IrValueId value, const MaterialAttributeDefinition& definition, Name pin) noexcept {
    auto text = context_.Names().Acquire(pin);
    return text ? context_.FitAttribute(value, definition, text.Value().View())
                : Result<IrValueId>::Failure(text.Error());
}

Result<IrValueId> MaterialLoweringContext::BlendShadingModel(IrValueId base, IrValueId layer,
                                                             IrValueId weight) noexcept {
    return detail::BlendShadingModelValue(context_, base, layer, weight);
}

} // namespace rocks::material
