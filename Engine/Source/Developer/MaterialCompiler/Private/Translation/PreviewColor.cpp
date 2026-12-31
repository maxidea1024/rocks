#include "PreviewColor.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialCompiler/MaterialAttributeEntry.h>
#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>

#include "LoweringContext.h"
#include "SurfaceMath.h"
#include "SurfaceRecord.h"

// 노드 미리보기 색의 규칙이다(Docs/Design/MaterialEditor 12.5b절 MED42).
namespace rocks::material::detail {

namespace {

// 색의 채널 수다.
constexpr uint8 PreviewColorComponents = 3;
// 위아래로 쌓은 두 표면을 섞는 비율이다(UE Substrate.ush SubstrateVerticalLayering).
constexpr float PreviewLayerMix = 0.5f;

// 칸 값이다. 비어 있으면 검정이다.
IrValueId PreviewField(SurfaceMath& m, const SurfaceRecord& record, SurfaceField field) noexcept {
    const IrValueId value = record.Field(field);
    return value != NoIrValue ? m.Splat3(value) : m.Vector3(0.0f);
}

// 고전 칸 표면의 색이다. shading model이 Unlit이면 방출 색, 아니면 Base Color다.
IrValueId PreviewClassic(SurfaceMath& m, const SurfaceRecord& record) noexcept {
    const IrValueId base = PreviewField(m, record, SurfaceField::BaseColor);
    const IrValueId model = record.Field(SurfaceField::ShadingModel);
    if (model == NoIrValue) {
        return base;
    }

    const IrValueId unlit = m.Equal(model, m.UInt(static_cast<uint32>(rocks::ShadingModel::Unlit)));
    return m.Select(unlit, PreviewField(m, record, SurfaceField::Emissive), base);
}

// 잎 표면의 색이다.
IrValueId PreviewLeaf(SurfaceMath& m, const SurfaceRecord& record) noexcept {
    switch (record.kind) {
    case SurfaceKind::Unlit:
        return PreviewField(m, record, SurfaceField::Emissive);
    case SurfaceKind::Slab: {
        const IrValueId f0 = record.slab[SlabValue::F0];
        return m.Lerp(record.slab[SlabValue::DiffuseAlbedo], f0, m.MetallicOfF0(m.Max3(f0)));
    }
    case SurfaceKind::SingleLayerWater:
        return m.Lerp(record.waterAlbedo, PreviewField(m, record, SurfaceField::BaseColor),
                      record.Field(SurfaceField::Opacity));
    case SurfaceKind::Classic:
        return PreviewClassic(m, record);
    default:
        return PreviewField(m, record, SurfaceField::BaseColor);
    }
}

// 두 자식의 색을 연산대로 합친다. Weight와 Decal은 first에 0–1로 자른 무게를 곱한다(UE
// SubstrateWeighting의 SafeWeight — ConvertToDecal은 Coverage를 무게로 넘긴다).
IrValueId PreviewCombine(SurfaceMath& m, const SurfaceRecord& record, IrValueId first,
                         IrValueId second) noexcept {
    if (record.kind == SurfaceKind::Decal) {
        return m.Mul(first, m.Saturate(record.operand));
    }

    switch (record.op) {
    case SurfaceOperator::HorizontalMix:
        return m.Lerp(first, second, record.operand);
    case SurfaceOperator::VerticalLayer:
        return m.Lerp(first, second, m.Scalar(PreviewLayerMix));
    case SurfaceOperator::Add:
        return m.Add(first, second);
    case SurfaceOperator::Weight:
        return m.Mul(first, m.Saturate(record.operand));
    case SurfaceOperator::Select:
        return m.Select(m.Greater(record.operand, m.Scalar(record.threshold)), second, first);
    }

    return first;
}

// 표면 트리를 잎부터 합친다. 깊은 트리가 C++ 스택을 쓰지 않게 반복으로 돈다. 여러 연산이 함께 쓰는
// 표면은 한 번만 계산한다(경로 수는 깊이에 따라 두 배씩 늘 수 있다).
struct PreviewSurfaceStep {
    IrValueId surface = NoIrValue;
    // 다음에 볼 자식 번호다.
    usize next = 0;
    IrValueId colors[2] = {NoIrValue, NoIrValue};
};

Result<IrValueId> PreviewSurface(LoweringContext& context, IrValueId surface) noexcept {
    SurfaceMath m(context);
    SystemAllocator scratch;
    Array<PreviewSurfaceStep> steps(scratch);
    HashMap<IrValueId, IrValueId> known(scratch);
    if (auto pushed = steps.TryPushBack(PreviewSurfaceStep{.surface = surface}); !pushed) {
        return Result<IrValueId>::Failure(pushed.Error());
    }

    IrValueId result = NoIrValue;
    while (!steps.IsEmpty()) {
        PreviewSurfaceStep& step = steps[steps.Size() - 1];
        const IrValueId* earlier = known.Find(step.surface);
        const SurfaceRecord* found = earlier == nullptr ? context.SurfaceOf(step.surface) : nullptr;
        if (earlier != nullptr) {
            result = *earlier;
        } else if (found == nullptr) {
            // 위쪽 오류가 이미 진단했거나 잇지 않은 자식이다.
            result = m.Vector3(0.0f);
        } else {
            const SurfaceRecord record = *found;
            const bool joins =
                record.kind == SurfaceKind::Operator || record.kind == SurfaceKind::Decal;
            const bool single =
                record.kind == SurfaceKind::Decal || record.op == SurfaceOperator::Weight;
            const usize children = !joins ? 0 : single ? 1 : 2;
            if (step.next < children) {
                const IrValueId child = record.children[step.next];
                if (auto pushed = steps.TryPushBack(PreviewSurfaceStep{.surface = child});
                    !pushed) {
                    return Result<IrValueId>::Failure(pushed.Error());
                }

                continue;
            }

            result = joins ? PreviewCombine(m, record, step.colors[0], step.colors[1])
                           : PreviewLeaf(m, record);
        }

        if (auto kept = known.InsertOrAssign(steps[steps.Size() - 1].surface, result); !kept) {
            return Result<IrValueId>::Failure(kept.Error());
        }

        if (auto removed = steps.TryRemoveAt(steps.Size() - 1); !removed) {
            return Result<IrValueId>::Failure(removed.Error());
        }

        if (!steps.IsEmpty()) {
            PreviewSurfaceStep& parent = steps[steps.Size() - 1];
            parent.colors[parent.next] = result;
            ++parent.next;
        }
    }

    if (auto status = m.Status(); !status) {
        return Result<IrValueId>::Failure(status.Error());
    }

    return Result<IrValueId>::Success(result);
}

// 속성 집합의 attribute다. 설정하지 않았으면 그 속성의 기본값이다.
Result<IrValueId> PreviewAttributes(LoweringContext& context, IrValueId value,
                                    StringView attribute) noexcept {
    SystemAllocator scratch;
    Array<MaterialAttributeEntry> entries(scratch);
    auto copied = context.CopyAttributes(value, entries);
    if (!copied) {
        return Result<IrValueId>::Failure(copied.Error());
    }

    const MaterialAttributeDefinition* shown =
        context.FindAttributeByName(attribute.IsEmpty() ? StringView("BaseColor") : attribute);
    return copied.Value() && shown != nullptr
               ? context.AttributeValue(entries.View(), *shown)
               : Result<IrValueId>::Failure(ErrorCode::InvalidArgument);
}

// 수 값을 Float3로 맞춘다. 두 채널이면 세 번째는 0이다.
Result<IrValueId> PreviewNumber(LoweringContext& context, IrValueId value) noexcept {
    const IrType type = context.TypeOf(value);
    IrValueId number = value;
    if (type.scalar == IrScalar::Bool) {
        auto one = context.One(IrFloat(type.components));
        auto zero = context.Zero(IrFloat(type.components));
        if (!one || !zero) {
            return Result<IrValueId>::Failure(!one ? one.Error() : zero.Error());
        }

        auto chosen = context.Select(value, one.Value(), zero.Value());
        if (!chosen || chosen.Value() == NoIrValue) {
            return chosen;
        }

        number = chosen.Value();
    } else {
        auto converted = context.Convert(value, IrScalar::Float);
        if (!converted || converted.Value() == NoIrValue) {
            return converted;
        }

        number = converted.Value();
    }

    if (type.components == 1) {
        return context.Splat(number, PreviewColorComponents);
    }

    if (type.components < PreviewColorComponents) {
        auto zero = context.FloatScalar(0.0f);
        return zero ? context.Append(number, zero.Value()) : Move(zero);
    }

    return context.Prefix(number, PreviewColorComponents);
}

} // namespace

Result<IrValueId> PreviewColorOf(LoweringContext& context, IrValueId value, StringView attribute,
                                 uint8& components) noexcept {
    components = PreviewColorComponents;
    const IrValue source = context.Builder().Value(value);
    if (source.op == IrOp::Pending) {
        // 아직 번역하지 않는 노드다. 결과에 닿는 자리 값이 그 노드를 진단한다(6.10절 MS2c1).
        return context.Builder().Pending(IrFloat(PreviewColorComponents),
                                         static_cast<IrPendingKind>(source.immediate[0]),
                                         static_cast<uint8>(source.immediate[1]),
                                         Guid{source.immediate[2], source.immediate[3]});
    }

    if (source.type.IsSurface()) {
        return PreviewSurface(context, value);
    }

    IrValueId number = value;
    if (source.type.IsAttributes()) {
        auto base = PreviewAttributes(context, value, attribute);
        if (!base || base.Value() == NoIrValue) {
            return base;
        }

        number = base.Value();
    } else if (source.type.IsTexture()) {
        auto sample = PreviewTextureSample(context, value);
        if (!sample || sample.Value() == NoIrValue) {
            return sample;
        }

        number = sample.Value();
    } else if (source.type.IsMatrix() || source.type.IsAggregate()) {
        if (auto reported = context.Error(MaterialDiagnosticCode::TypeMismatch, "EmissiveColor",
                                          "This value has no preview color");
            !reported) {
            return Result<IrValueId>::Failure(reported.Error());
        }

        return Result<IrValueId>::Success(NoIrValue);
    }

    components = context.TypeOf(number).components;
    return PreviewNumber(context, number);
}

} // namespace rocks::material::detail
