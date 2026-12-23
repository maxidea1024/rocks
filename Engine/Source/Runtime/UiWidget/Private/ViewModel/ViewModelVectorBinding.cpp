#include "ViewModelVectorBinding.h"
#include "../Animation/WidgetAnimationProperties.h"

#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>

// 칸 넷짜리 struct 결합 구현이다(검사는 Compile, 읽고 쓰기는 WidgetViewModels가 부른다).
namespace rocks::ui {

namespace {

constexpr usize VectorComponentCount = 4;
constexpr StringView ColorComponentNames[VectorComponentCount] = {"r", "g", "b", "a"};
constexpr StringView MarginComponentNames[VectorComponentCount] = {"x", "y", "z", "w"};

// 필드의 도구 이름이다(도구 이름이 없으면 C++ 이름).
StringView VectorFieldName(const FieldSchema& field) noexcept {
    const Span<const char> name = EffectiveToolName(field);
    return StringView(name.Data(), name.Size());
}

} // namespace

bool IsViewModelVectorBinding(const TypeLease& source, Guid sourceField, const TypeLease& target,
                              Guid targetField) noexcept {
    const usize from = source.FieldIndex(sourceField);
    const usize to = target.FieldIndex(targetField);
    if (from == TypeLease::NoField || to == TypeLease::NoField) {
        return false;
    }

    const ValueType& value = source.Schema().fields[from].value;
    const ValueType& wanted = target.Schema().fields[to].value;
    return value.kind == ValueKind::Struct && wanted.kind == ValueKind::Struct &&
           value.type == wanted.type &&
           (value.type == GeneratedType<LinearColor>::Id() ||
            value.type == GeneratedType<Vec4>::Id());
}

Result<void> ResolveViewModelVectorBinding(const TypeLease& source, const TypeLease& target,
                                           const ViewModelBinding& binding,
                                           CompiledViewModelVector& out,
                                           WidgetCompileDiagnosticCode& code) noexcept {
    const auto fail = [&code](WidgetCompileDiagnosticCode reason, ErrorCode error) noexcept {
        code = reason;
        return Result<void>::Failure(error);
    };

    code = WidgetCompileDiagnosticCode::None;
    if (binding.mode != ViewModelBindingMode::OneWay &&
        binding.mode != ViewModelBindingMode::OneTime) {
        return fail(WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid,
                    ErrorCode::InvalidArgument);
    }

    const FieldSchema& field = target.Schema().fields[target.FieldIndex(binding.targetField)];
    const bool color = field.value.type == GeneratedType<LinearColor>::Id();
    const auto property = FindWidgetAnimationProperty(target, false, VectorFieldName(field));
    if (!property || (property.Value().kind == WidgetAnimationPropertyKind::Color) != color) {
        return fail(WidgetCompileDiagnosticCode::BindingInvalid, ErrorCode::Unsupported);
    }

    if (binding.mode == ViewModelBindingMode::OneWay &&
        source.NotifyIndex(binding.sourceField) == NotifyIndexNone) {
        return fail(WidgetCompileDiagnosticCode::ViewModelNotifyMissing,
                    ErrorCode::InvalidArgument);
    }

    const TypeSchema& schema =
        color ? GeneratedType<LinearColor>::Schema() : GeneratedType<Vec4>::Schema();
    const auto& names = color ? ColorComponentNames : MarginComponentNames;
    CompiledViewModelVector made;
    for (usize component = 0; component < VectorComponentCount; ++component) {
        for (const FieldSchema& member : schema.fields) {
            if (VectorFieldName(member) == names[component]) {
                made.components[component] = member.id;
            }
        }
    }

    made.write = property.Value().write;
    out = made;
    return Result<void>::Success();
}

Result<void> ApplyViewModelVector(ObjectRegistry& objects, ObjectHandle end, Guid field,
                                  const CompiledViewModelVector& vector,
                                  ObjectHandle target) noexcept {
    float read[VectorComponentCount] = {};
    FieldValue value(objects.ObjectAllocator());
    for (usize component = 0; component < VectorComponentCount; ++component) {
        const PathStep steps[] = {{field}, {vector.components[component]}};
        if (auto got = PathRead(objects, objects.OwnerAccess(), PathTarget(end),
                                PropertyPath{Span<const PathStep>(steps)}, value);
            !got) {
            return got;
        }

        read[component] = value.float32;
    }

    return vector.write(objects, target, Vec4{read[0], read[1], read[2], read[3]});
}

} // namespace rocks::ui
