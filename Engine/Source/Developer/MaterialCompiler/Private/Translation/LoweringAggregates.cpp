#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <MaterialSchema/MaterialAttributeTable.h>

#include "ClassicSurface.h"
#include "DiagnosticText.h"
#include "LoweringContext.h"
#include "Translator.h"

// 사용자 aggregate의 배치 해석·기본값·칸 맞춤·칸별 선택이다(Docs/Design/MaterialSystem 6.12절 개정
// 88, UE MaterialIREmitter.cpp:498–527·739–757·1580–1693·3098–3200).
namespace rocks::material::detail {

namespace {

// 칸 종류의 수 성분 수다(수 칸이 아니면 0).
uint8 NumericComponents(MaterialAggregateAttributeType type) noexcept {
    switch (type) {
    case MaterialAggregateAttributeType::Bool1:
    case MaterialAggregateAttributeType::UInt1:
    case MaterialAggregateAttributeType::Float1:
        return 1;
    case MaterialAggregateAttributeType::Bool2:
    case MaterialAggregateAttributeType::UInt2:
    case MaterialAggregateAttributeType::Float2:
        return 2;
    case MaterialAggregateAttributeType::Bool3:
    case MaterialAggregateAttributeType::UInt3:
    case MaterialAggregateAttributeType::Float3:
        return 3;
    case MaterialAggregateAttributeType::Bool4:
    case MaterialAggregateAttributeType::UInt4:
    case MaterialAggregateAttributeType::Float4:
        return 4;
    case MaterialAggregateAttributeType::Normal:
    case MaterialAggregateAttributeType::ShadingModel:
    case MaterialAggregateAttributeType::MaterialAttributes:
    case MaterialAggregateAttributeType::SubstrateData:
    case MaterialAggregateAttributeType::Aggregate:
        break;
    }

    return 0;
}

// 칸 종류의 IR 형이다(UE GetMaterialAggregateAttributeType — ShadingModel은 Rocks 속성과 같은
// uint). 모르는 값이면 false다.
bool SlotIrType(MaterialAggregateAttributeType type, IrType& out) noexcept {
    const uint8 components = NumericComponents(type);
    switch (type) {
    case MaterialAggregateAttributeType::Bool1:
    case MaterialAggregateAttributeType::Bool2:
    case MaterialAggregateAttributeType::Bool3:
    case MaterialAggregateAttributeType::Bool4:
        out = IrBool(components);
        return true;
    case MaterialAggregateAttributeType::UInt1:
    case MaterialAggregateAttributeType::UInt2:
    case MaterialAggregateAttributeType::UInt3:
    case MaterialAggregateAttributeType::UInt4:
        out = IrUInt(components);
        return true;
    case MaterialAggregateAttributeType::Float1:
    case MaterialAggregateAttributeType::Float2:
    case MaterialAggregateAttributeType::Float3:
    case MaterialAggregateAttributeType::Float4:
        out = IrFloat(components);
        return true;
    case MaterialAggregateAttributeType::Normal:
        out = IrFloat(3);
        return true;
    case MaterialAggregateAttributeType::ShadingModel:
        out = IrUInt(1);
        return true;
    case MaterialAggregateAttributeType::MaterialAttributes:
        out = IrAttributesType();
        return true;
    case MaterialAggregateAttributeType::SubstrateData:
        out = IrSurfaceType();
        return true;
    case MaterialAggregateAttributeType::Aggregate:
        out = IrAggregateType();
        return true;
    }

    return false;
}

// 칸 기본값이 범위 안인가(쓰는 성분만 — 유한, UInt는 0 이상 uint32 이하).
bool DefaultInRange(const MaterialAggregateSnapshotAttribute& attribute) noexcept {
    const uint8 components = NumericComponents(attribute.type);
    const bool unsignedSlot = attribute.type >= MaterialAggregateAttributeType::UInt1 &&
                              attribute.type <= MaterialAggregateAttributeType::UInt4;
    for (uint8 index = 0; index < components; ++index) {
        const float value = attribute.defaultValue[index];
        if (!(value == value) || value > NumericLimits<float>::Max() ||
            value < -NumericLimits<float>::Max()) {
            return false;
        }

        if (unsignedSlot &&
            (value < 0.0f || value >= static_cast<float>(NumericLimits<uint32>::Max()))) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<uint32> LoweringContext::ResolveAggregate(Guid asset) noexcept {
    SystemAllocator scratch;
    Array<Guid> path(scratch);
    return ResolveAggregateAt(asset, path);
}

Result<uint32> LoweringContext::ResolveAggregateAt(Guid asset, Array<Guid>& path) noexcept {
    const uint32 known = translator_.FindAggregateLayout(asset);
    if (known != NoAggregateLayout) {
        return Result<uint32>::Success(known);
    }

    const MaterialSourceProvider* sources = translator_.Input().sources;
    const MaterialAggregateSnapshot* snapshot =
        sources == nullptr ? nullptr : sources->FindAggregate(asset);
    if (snapshot == nullptr) {
        if (auto reported = Error(MaterialDiagnosticCode::MissingInput, StringView(),
                                  "Material aggregate asset is not available");
            !reported) {
            return Result<uint32>::Failure(reported.Error());
        }

        return Result<uint32>::Success(NoAggregateLayout);
    }

    SystemAllocator scratch;
    String message(scratch);
    auto fail = [&](MaterialDiagnosticCode code,
                    Span<const DiagnosticTextPart> parts) noexcept -> Result<uint32> {
        if (auto appended = AppendDiagnosticText(message, parts); !appended) {
            return Result<uint32>::Failure(appended.Error());
        }

        if (auto reported = Error(code, StringView(), message.View()); !reported) {
            return Result<uint32>::Failure(reported.Error());
        }

        return Result<uint32>::Success(NoAggregateLayout);
    };

    for (Guid visiting : path) {
        if (visiting == asset) {
            const DiagnosticTextPart parts[] = {DiagnosticWord("Material aggregate '"),
                                                DiagnosticWord(snapshot->name),
                                                DiagnosticWord("' references itself")};
            return fail(MaterialDiagnosticCode::FunctionCycle, parts);
        }
    }

    if (path.Size() >= MaxMaterialAggregateNesting) {
        const DiagnosticTextPart parts[] = {
            DiagnosticWord("Material aggregate nesting is too deep")};
        return fail(MaterialDiagnosticCode::BudgetExceeded, parts);
    }

    if (auto added = translator_.AddDependency(MaterialDependencyRole::Aggregate, asset); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    const Span<const MaterialAggregateSnapshotAttribute> attributes = snapshot->attributes;
    for (usize index = 0; index < attributes.Size(); ++index) {
        const MaterialAggregateSnapshotAttribute& attribute = attributes[index];
        if (attribute.name.IsEmpty()) {
            const DiagnosticTextPart parts[] = {
                DiagnosticWord("Material aggregate '"), DiagnosticWord(snapshot->name),
                DiagnosticWord("' has an attribute without a name")};
            return fail(MaterialDiagnosticCode::InvalidProperty, parts);
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (SameAggregateSlotName(attributes[earlier].name, attribute.name)) {
                const DiagnosticTextPart parts[] = {
                    DiagnosticWord("Material aggregate '"), DiagnosticWord(snapshot->name),
                    DiagnosticWord("' has duplicate attribute '"), DiagnosticWord(attribute.name),
                    DiagnosticWord("'")};
                return fail(MaterialDiagnosticCode::InvalidProperty, parts);
            }
        }

        if (!DefaultInRange(attribute)) {
            const DiagnosticTextPart parts[] = {
                DiagnosticWord("Default value of attribute '"), DiagnosticWord(attribute.name),
                DiagnosticWord("' in material aggregate '"), DiagnosticWord(snapshot->name),
                DiagnosticWord("' is out of range")};
            return fail(MaterialDiagnosticCode::InvalidProperty, parts);
        }
    }

    if (auto pushed = path.TryPushBack(asset); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    Array<AggregateSlot> slots(scratch);
    for (const MaterialAggregateSnapshotAttribute& attribute : attributes) {
        AggregateSlot slot;
        slot.name = attribute.name;
        slot.type = attribute.type;
        for (usize component = 0; component < MaterialAggregateDefaultComponents; ++component) {
            slot.defaultValue[component] = attribute.defaultValue[component];
        }

        if (!SlotIrType(attribute.type, slot.irType)) {
            const DiagnosticTextPart parts[] = {
                DiagnosticWord("Attribute '"), DiagnosticWord(attribute.name),
                DiagnosticWord("' of material aggregate '"), DiagnosticWord(snapshot->name),
                DiagnosticWord("' has an unknown type")};
            return fail(MaterialDiagnosticCode::InvalidProperty, parts);
        }

        if (attribute.type == MaterialAggregateAttributeType::Aggregate) {
            if (attribute.aggregate == Guid{}) {
                const DiagnosticTextPart parts[] = {
                    DiagnosticWord("Attribute '"), DiagnosticWord(attribute.name),
                    DiagnosticWord("' of material aggregate '"), DiagnosticWord(snapshot->name),
                    DiagnosticWord("' has no aggregate")};
                return fail(MaterialDiagnosticCode::InvalidProperty, parts);
            }

            auto nested = ResolveAggregateAt(attribute.aggregate, path);
            if (!nested || nested.Value() == NoAggregateLayout) {
                return nested;
            }

            slot.nested = nested.Value();
        }

        if (auto added = slots.TryPushBack(slot); !added) {
            return Result<uint32>::Failure(added.Error());
        }
    }

    (void)path.TryPopBack();
    return translator_.AddAggregateLayout(asset, snapshot->name, slots.View());
}

const AggregateLayout& LoweringContext::AggregateLayoutAt(uint32 layout) const noexcept {
    return translator_.AggregateLayoutAt(layout);
}

const AggregateSlot& LoweringContext::AggregateSlotAt(uint32 layout, uint32 index) const noexcept {
    return translator_.AggregateSlotAt(layout, index);
}

Result<IrValueId> LoweringContext::MakeAggregate(uint32 layout,
                                                 Span<const IrValueId> values) noexcept {
    return translator_.AddAggregate(layout, values);
}

Result<bool> LoweringContext::CopyAggregate(IrValueId value, uint32& layout,
                                            Array<IrValueId>& out) const noexcept {
    return translator_.CopyAggregate(value, layout, out);
}

Result<IrValueId> LoweringContext::AggregateDefault(uint32 layout) noexcept {
    SystemAllocator scratch;
    Array<IrValueId> values(scratch);
    const uint32 count = AggregateLayoutAt(layout).slotCount;
    for (uint32 index = 0; index < count; ++index) {
        // 칸 참조는 기본값을 만드는 동안(배치 표가 자라지 않는다) 유효하다.
        auto value = AggregateSlotDefault(AggregateSlotAt(layout, index));
        if (!value) {
            return value;
        }

        if (value.Value() == NoIrValue) {
            return Result<IrValueId>::Success(NoIrValue);
        }

        if (auto added = values.TryPushBack(value.Value()); !added) {
            return Result<IrValueId>::Failure(added.Error());
        }
    }

    return MakeAggregate(layout, values.View());
}

Result<IrValueId> LoweringContext::AggregateSlotDefault(const AggregateSlot& slot) noexcept {
    const uint8 components = NumericComponents(slot.type);
    switch (slot.type) {
    case MaterialAggregateAttributeType::Bool1:
    case MaterialAggregateAttributeType::Bool2:
    case MaterialAggregateAttributeType::Bool3:
    case MaterialAggregateAttributeType::Bool4: {
        bool values[MaxIrComponents] = {};
        for (uint8 index = 0; index < components; ++index) {
            values[index] = slot.defaultValue[index] != 0.0f;
        }

        return Builder().BoolConstant(Span<const bool>(values, components));
    }
    case MaterialAggregateAttributeType::UInt1:
    case MaterialAggregateAttributeType::UInt2:
    case MaterialAggregateAttributeType::UInt3:
    case MaterialAggregateAttributeType::UInt4: {
        uint32 values[MaxIrComponents] = {};
        for (uint8 index = 0; index < components; ++index) {
            values[index] = static_cast<uint32>(slot.defaultValue[index]);
        }

        return Builder().UIntConstant(Span<const uint32>(values, components));
    }
    case MaterialAggregateAttributeType::Float1:
    case MaterialAggregateAttributeType::Float2:
    case MaterialAggregateAttributeType::Float3:
    case MaterialAggregateAttributeType::Float4:
        return FloatConstant(Span<const float>(slot.defaultValue, components), StringView());
    case MaterialAggregateAttributeType::Normal: {
        // 속성 Normal 기본값과 같다(UE EmitNormalDefaultValue).
        const MaterialAttributeDefinition* normal = FindAttributeByName("Normal");
        if (normal == nullptr) {
            return Result<IrValueId>::Failure(ErrorCode::InvalidArgument);
        }

        return AttributeDefault(*normal);
    }
    case MaterialAggregateAttributeType::ShadingModel: {
        // 머티리얼의 첫 shading model이다(UE GetFirstShadingModel — traits.shadingModel,
        // FromMaterialExpression이면 숨은 변환과 같이 DefaultLit — 6.12절 개정 58·88).
        const ShadingModelPreset preset = Traits().shadingModel;
        return ShadingModelPresetConstant(
            *this, static_cast<int64>(preset == ShadingModelPreset::FromMaterialExpression
                                          ? ShadingModelPreset::DefaultLit
                                          : preset));
    }
    case MaterialAggregateAttributeType::MaterialAttributes:
        return MakeAttributes({});
    case MaterialAggregateAttributeType::SubstrateData: {
        // 기본 표면이다(UE SubstrateDefaultSlab — SurfaceFromAttributes 입력 없음과 같다). 번역마다
        // 한 값을 같이 써서 둘 다 기본값인 칸이 선택에서 접힌다(UE 기본 slab도 값 하나다).
        const IrValueId cached = translator_.AggregateDefaultSurface();
        if (cached != NoIrValue) {
            return Result<IrValueId>::Success(cached);
        }

        auto made = ClassicSurfaceFromAttributes(*this, {}, ShadingModelPreset::DefaultLit);
        if (made && made.Value() != NoIrValue) {
            translator_.SetAggregateDefaultSurface(made.Value());
        }

        return made;
    }
    case MaterialAggregateAttributeType::Aggregate:
        return AggregateDefault(slot.nested);
    }

    return Result<IrValueId>::Failure(ErrorCode::InvalidArgument);
}

StringView LoweringContext::ValueTypeName(IrValueId value) const noexcept {
    const IrType type = TypeOf(value);
    if (type.IsAggregate()) {
        SystemAllocator scratch;
        Array<IrValueId> slots(scratch);
        uint32 layout = NoAggregateLayout;
        auto copied = CopyAggregate(value, layout, slots);
        if (copied && copied.Value()) {
            return AggregateLayoutAt(layout).name;
        }
    }

    return LoweringTypeName(type);
}

StringView LoweringContext::SlotTypeName(const AggregateSlot& slot) const noexcept {
    if (slot.type == MaterialAggregateAttributeType::Aggregate) {
        return AggregateLayoutAt(slot.nested).name;
    }

    return LoweringTypeName(slot.irType);
}

Result<IrValueId> LoweringContext::ConstructCast(IrValueId value, IrType type) noexcept {
    const IrType source = TypeOf(value);
    IrValueId result = value;
    if (type.components == 1) {
        // 스칼라는 앞 성분이다.
        auto first = Prefix(result, 1);
        if (!first || first.Value() == NoIrValue) {
            return first;
        }

        result = first.Value();
    } else if (source.components == 1) {
        // 스칼라는 복제한다(수 종류를 먼저 바꾼다).
        auto converted = Convert(result, type.scalar);
        if (!converted || converted.Value() == NoIrValue) {
            return converted;
        }

        return Splat(converted.Value(), type.components);
    } else if (source.components > type.components) {
        auto prefix = Prefix(result, type.components);
        if (!prefix || prefix.Value() == NoIrValue) {
            return prefix;
        }

        result = prefix.Value();
    }

    auto converted = Convert(result, type.scalar);
    if (!converted || converted.Value() == NoIrValue) {
        return converted;
    }

    result = converted.Value();
    const uint8 have = TypeOf(result).components;
    if (have < type.components) {
        // 넓히면 남은 성분은 0이다(UE CastToPrimitive).
        auto zero = Zero(IrType{type.scalar, static_cast<uint8>(type.components - have), 1});
        if (!zero || zero.Value() == NoIrValue) {
            return zero;
        }

        return Append(result, zero.Value());
    }

    return Result<IrValueId>::Success(result);
}

Result<IrValueId> LoweringContext::FitAggregateSlot(IrValueId value, const AggregateSlot& slot,
                                                    StringView pin) noexcept {
    if (value == NoIrValue) {
        return Result<IrValueId>::Success(NoIrValue);
    }

    const IrType source = TypeOf(value);
    bool fits = false;
    if (slot.irType.IsAttributes()) {
        fits = source.IsAttributes();
    } else if (slot.irType.IsSurface()) {
        fits = source.IsSurface();
    } else if (slot.irType.IsAggregate()) {
        SystemAllocator scratch;
        Array<IrValueId> slots(scratch);
        uint32 layout = NoAggregateLayout;
        auto copied = CopyAggregate(value, layout, slots);
        if (!copied) {
            return Result<IrValueId>::Failure(copied.Error());
        }

        fits = copied.Value() && layout == slot.nested;
    } else if (!source.IsOpaque() && !source.IsMatrix()) {
        return ConstructCast(value, slot.irType);
    }

    if (fits) {
        return Result<IrValueId>::Success(value);
    }

    SystemAllocator scratch;
    String message(scratch);
    const DiagnosticTextPart parts[] = {
        DiagnosticWord("Cannot construct a '"), DiagnosticWord(SlotTypeName(slot)),
        DiagnosticWord("' from a '"), DiagnosticWord(ValueTypeName(value)), DiagnosticWord("'.")};
    if (auto appended = AppendDiagnosticText(message, parts); !appended) {
        return Result<IrValueId>::Failure(appended.Error());
    }

    if (auto reported = Error(MaterialDiagnosticCode::TypeMismatch, pin, message.View());
        !reported) {
        return Result<IrValueId>::Failure(reported.Error());
    }

    return Result<IrValueId>::Success(NoIrValue);
}

Result<IrValueId> LoweringContext::SelectAggregates(IrValueId condition, IrValueId whenTrue,
                                                    IrValueId whenFalse, bool branch) noexcept {
    SystemAllocator scratch;
    Array<IrValueId> first(scratch);
    Array<IrValueId> second(scratch);
    uint32 firstLayout = NoAggregateLayout;
    uint32 secondLayout = NoAggregateLayout;
    auto a = CopyAggregate(whenTrue, firstLayout, first);
    auto b = CopyAggregate(whenFalse, secondLayout, second);
    if (!a || !b) {
        return Result<IrValueId>::Failure(!a ? a.Error() : b.Error());
    }

    String message(scratch);
    if (!a.Value() || !b.Value() || firstLayout != secondLayout) {
        // UE CheckIsAggregate 문구다(기대 형은 참 쪽 — 참 쪽이 aggregate가 아니면 거짓 쪽).
        const IrValueId expected = a.Value() ? whenTrue : whenFalse;
        const IrValueId actual = a.Value() ? whenFalse : whenTrue;
        const bool actualAggregate = a.Value() && b.Value();
        const DiagnosticTextPart mismatch[] = {
            DiagnosticWord("Expected a value of aggregate type '"),
            DiagnosticWord(ValueTypeName(expected)),
            DiagnosticWord("', got a value of aggregate type '"),
            DiagnosticWord(ValueTypeName(actual)), DiagnosticWord("' instead.")};
        const DiagnosticTextPart notAggregate[] = {
            DiagnosticWord("Expected an aggregate value, got a '"),
            DiagnosticWord(ValueTypeName(actual)), DiagnosticWord("' instead.")};
        auto appended = actualAggregate ? AppendDiagnosticText(message, mismatch)
                                        : AppendDiagnosticText(message, notAggregate);
        if (!appended) {
            return Result<IrValueId>::Failure(appended.Error());
        }

        if (auto reported =
                Error(MaterialDiagnosticCode::TypeMismatch, StringView(), message.View());
            !reported) {
            return Result<IrValueId>::Failure(reported.Error());
        }

        return Result<IrValueId>::Success(NoIrValue);
    }

    Array<IrValueId> chosen(scratch);
    for (usize index = 0; index < first.Size(); ++index) {
        IrValueId value = first[index];
        if (first[index] != second[index]) {
            if (TypeOf(first[index]).IsSurface()) {
                if (auto reported = Error(MaterialDiagnosticCode::TypeMismatch, StringView(),
                                          "Cannot select values of type 'Substrate'");
                    !reported) {
                    return Result<IrValueId>::Failure(reported.Error());
                }

                return Result<IrValueId>::Success(NoIrValue);
            }

            auto selected = branch ? Branch(condition, first[index], second[index])
                                   : Select(condition, first[index], second[index]);
            if (!selected || selected.Value() == NoIrValue) {
                return selected;
            }

            value = selected.Value();
        }

        if (auto added = chosen.TryPushBack(value); !added) {
            return Result<IrValueId>::Failure(added.Error());
        }
    }

    return MakeAggregate(firstLayout, chosen.View());
}

} // namespace rocks::material::detail
