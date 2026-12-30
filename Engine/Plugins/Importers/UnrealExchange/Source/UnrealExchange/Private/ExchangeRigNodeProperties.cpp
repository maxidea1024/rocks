#include "ExchangeRigNodeProperties.h"

#include <Collision/CollisionTraceFilter.generated.h>
#include <ControlRig/RigAttributeType.generated.h>
#include <ControlRig/RigChainAlignment.generated.h>
#include <ControlRig/RigControlAxis.generated.h>
#include <ControlRig/RigControlRole.generated.h>
#include <ControlRig/RigControlType.generated.h>
#include <ControlRig/RigControlValueType.generated.h>
#include <ControlRig/RigMetadataScope.generated.h>
#include <ControlRig/RigMetadataType.generated.h>
#include <ControlRig/RigModifyMode.generated.h>
#include <ControlRig/RigModuleLevel.generated.h>
#include <ControlRig/RigNoiseType.generated.h>
#include <ControlRig/RigParentTarget.generated.h>
#include <ControlRig/RigPoleKind.generated.h>
#include <ControlRig/RigRandomType.generated.h>
#include <ControlRig/RigRbfInputType.generated.h>
#include <ControlRig/RigRbfKernel.generated.h>
#include <ControlRig/RigRbfRotationDistance.generated.h>
#include <ControlRig/RigRbfVectorDistance.generated.h>
#include <ControlRig/RigRotationMix.generated.h>
#include <ControlRig/RigRotationOrder.generated.h>
#include <ControlRig/RigSpaceValueType.generated.h>
#include <ControlRig/RigSplineFrames.generated.h>
#include <ControlRig/RigSplinePointType.generated.h>
#include <ControlRig/RigSplineRatio.generated.h>
#include <ControlRig/RigSplineType.generated.h>
#include <ControlRig/RigSplineUp.generated.h>
#include <ControlRig/RigTargetKind.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Curves/TangentCurve.generated.h>
#include <IkRig/FullBodyIkRootBehavior.generated.h>
#include <Meta/GeneratedType.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigBodyProperty.h"
#include "ExchangeRigCurveProperty.h"

namespace rocks::exchange_detail {

namespace exchange_rig_node_properties {

StringView TextOf(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// 필드의 열거형이 T면 참이고 결과를 out에 둔다.
template <typename T>
bool WriteAs(nodegraph::NodePropertyWriter& writer, const FieldSchema& field, StringView name,
             StringView wanted, Result<void>& out) noexcept {
    if (field.value.type != GeneratedType<T>::Id()) {
        return false;
    }

    for (const EnumeratorSchema& item : GeneratedType<T>::Schema().values) {
        if (TextOf(item.name) == wanted) {
            out = writer.WriteEnum(name, static_cast<T>(item.value));
        }
    }

    return true;
}

template <typename... Types>
Result<void> WriteEnumerator(nodegraph::NodePropertyWriter& writer, const FieldSchema& field,
                             StringView name, StringView wanted) noexcept {
    auto done = Result<void>::Failure(ErrorCode::TypeMismatch);
    (void)(WriteAs<Types>(writer, field, name, wanted, done) || ...);
    return done;
}

Result<void> WriteNames(nodegraph::NodePropertyWriter& writer, StringView field, JsonValue value,
                        Allocator& allocator) noexcept {
    Array<StringView> names(allocator);
    for (usize index = 0; value.IsArray() && index < value.Size(); ++index) {
        StringView name;
        if (!ReadString(value.At(index), name) || name.IsEmpty() || name == "None") {
            continue;
        }

        if (auto kept = names.TryPushBack(name); !kept) {
            return kept;
        }
    }

    return writer.WriteTextArray(field, names.View());
}

} // namespace exchange_rig_node_properties

Result<void> WriteExchangeRigProperty(nodegraph::NodePropertyWriter& writer,
                                      const TypeSchema& schema, StringView name, JsonValue value,
                                      Allocator& allocator) noexcept {
    using namespace exchange_rig_node_properties;

    const FieldSchema* field = nullptr;
    for (const FieldSchema& item : schema.fields) {
        field = TextOf(item.name) == name ? &item : field;
    }

    if (field == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const auto mismatch = []() noexcept { return Result<void>::Failure(ErrorCode::TypeMismatch); };
    if (field->value.kind == ValueKind::Enum) {
        StringView wanted;
        return ReadString(value, wanted)
                   ? WriteEnumerator<CollisionTraceFilter, FullBodyIkRootBehavior, RigAttributeType,
                                     RigChainAlignment, RigControlAxis, RigControlRole,
                                     RigControlType, RigControlValueType, RigMetadataScope,
                                     RigMetadataType, RigModifyMode, RigModuleLevel, RigNoiseType,
                                     RigParentTarget, RigPoleKind, RigRandomType, RigRbfInputType,
                                     RigRbfKernel, RigRbfRotationDistance, RigRbfVectorDistance,
                                     RigRotationMix, RigRotationOrder, RigSpaceValueType,
                                     RigSplineFrames, RigSplinePointType, RigSplineRatio,
                                     RigSplineType, RigSplineUp, RigTargetKind>(writer, *field,
                                                                                name, wanted)
                   : mismatch();
    }

    if (field->value.kind == ValueKind::Bool) {
        bool flag = false;
        return ReadBool(value, flag) ? writer.WriteBool(name, flag) : mismatch();
    }

    if (field->value.kind == ValueKind::Struct &&
        field->value.type == GeneratedType<TangentCurve>::Id()) {
        return WriteExchangeRigCurve(writer, name, value, allocator);
    }

    if (IsExchangeRigBodyField(*field)) {
        return WriteExchangeRigBodyProperty(writer, *field, name, value, allocator);
    }

    if (field->value.kind == ValueKind::Array && field->element.kind == ValueKind::Name) {
        return WriteNames(writer, name, value, allocator);
    }

    const auto number =
        value.IsNumber() ? value.TryGetDouble() : Result<double>::Failure(ErrorCode::TypeMismatch);
    if (!number) {
        return mismatch();
    }

    switch (field->value.kind) {
    case ValueKind::Float32:
        return writer.WriteFloat(name, static_cast<float>(number.Value()));
    case ValueKind::Float64:
        return writer.WriteDouble(name, number.Value());
    default:
        break;
    }

    const auto integer = value.TryGetInt64();
    return integer ? writer.WriteInteger(name, integer.Value()) : mismatch();
}

} // namespace rocks::exchange_detail
