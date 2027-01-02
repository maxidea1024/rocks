#include "PlantParameterWriter.h"

#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/InstancedStruct.h>
#include <Object/TypeRegistry.h>
#include <Object/ValueLocation.h>
#include <ObjectSerialization/StructRecord.h>
#include <Core/Math/MathUtility.h>
#include <PropertyBinding/PropertyBindingPath.h>
#include <PropertyBinding/PropertyCopyRules.h>
#include <PropertyBinding/PropertyCopyValues.h>

namespace rocks::plant {

namespace {

using Written = Result<PlantGraphProblemKind>;

// 사람이 고칠 수 없는 필드다.
constexpr uint32 ClosedFieldFlags =
    static_cast<uint32>(FieldFlags::ReadOnly) | static_cast<uint32>(FieldFlags::Transient);

// 메모리가 모자란 것만 그대로 알리고, 나머지는 자료의 잘못이라 kind로 바꾼다.
Written Explain(ErrorCode error, PlantGraphProblemKind kind) noexcept {
    return error == ErrorCode::OutOfMemory ? Written::Failure(error) : Written::Success(kind);
}

double NumberFor(const PlantParameterValue& value, const PlantParameterTarget& target) noexcept {
    double number = value.number;
    const PlantGraphParameter& parameter = value.parameter;
    if (target.isRemapped && parameter.type != PlantParameterType::Toggle) {
        const double range = parameter.maximum - parameter.minimum;
        const double ratio = range > 0.0 ? (number - parameter.minimum) / range : 0.0;
        number = target.atMinimum * (1.0 - ratio) + target.atMaximum * ratio;
    }

    return number;
}

bool IsReal(ValueKind kind) noexcept {
    return kind == ValueKind::Float32 || kind == ValueKind::Float64;
}

// number를 kind의 필드에 쓴다. 정수 필드에는 가장 가까운 정수를 넣는다.
bool WriteNumber(PlantParameterType type, double number, ValueKind kind, void* field) noexcept {
    const bool isInteger = type == PlantParameterType::Integer;
    if (kind == ValueKind::Bool || !math::IsFinite(number) || (!isInteger && !IsReal(kind)) ||
        !PropertyCopyRules::CanPromote(ValueKind::Float64, kind)) {
        return false;
    }

    const double stored = IsReal(kind) ? number : math::Round(number);
    PropertyCopyValues::Promote(ValueKind::Float64, &stored, kind, field);
    return true;
}

template <class T>
Result<bool> WriteReference(const SoftObjectRef<Asset>& value, TypeId wanted,
                            void* field) noexcept {
    if (wanted != GeneratedType<T>::Id()) {
        return Result<bool>::Success(false);
    }

    auto assigned =
        static_cast<SoftObjectRef<T>*>(field)->TryAssign(value.asset, value.objectPath.View());
    return assigned ? Result<bool>::Success(true) : Result<bool>::Failure(assigned.Error());
}

// 값을 location의 필드 field에 쓴다. 형식이 맞지 않으면 거짓이다. 오류: 할당 실패, 잘못된 참조.
Result<bool> WriteField(const PlantParameterValue& value, const PlantParameterTarget& target,
                        const ValueLocation& location, void* field) noexcept {
    const PlantParameterType type = value.parameter.type;
    switch (type) {
    case PlantParameterType::Number:
    case PlantParameterType::Integer:
        return Result<bool>::Success(
            WriteNumber(type, NumberFor(value, target), location.Kind(), field));
    case PlantParameterType::Toggle: {
        if (location.Kind() != ValueKind::Bool) {
            return Result<bool>::Success(false);
        }

        const bool isOn = value.number != 0.0;
        if (location.IsBit()) {
            location.WriteBit()(field, isOn);
        } else {
            *static_cast<bool*>(field) = isOn;
        }

        return Result<bool>::Success(true);
    }
    case PlantParameterType::Mesh:
    case PlantParameterType::Material:
        break;
    }

    if (location.Kind() != ValueKind::SoftObjectReference) {
        return Result<bool>::Success(false);
    }

    const TypeId wanted = location.TargetType();
    if (type == PlantParameterType::Mesh) {
        return WriteReference<StaticMesh>(value.object, wanted, field);
    }

    auto written = WriteReference<MaterialBase>(value.object, wanted, field);
    return written && !written.Value()
               ? WriteReference<MaterialInstance>(value.object, wanted, field)
               : Move(written);
}

} // namespace

Result<PlantGraphProblemKind>
PlantParameterWriter::Write(const PlantParameterValue& value, const PlantParameterTarget& target,
                            const PlantNodeType& type, nodegraph::GraphNode& node) const noexcept {
    constexpr PlantGraphProblemKind Bad = PlantGraphProblemKind::BadParameter;
    for (const PropertyBindingSegment& segment : target.path) {
        // 배열의 원소는 순번으로 가리켜, 앞의 줄을 지우면 말없이 다른 줄이 된다.
        if (segment.arrayIndex != PropertyBindingNoIndex) {
            return Written::Success(Bad);
        }
    }

    TypeRegistry& types = objects_.Types();
    auto lease = types.AcquireValueType(type.settings().id, TypeKind::Struct);
    if (!lease) {
        return Explain(lease.Error(), Bad);
    }

    PropertyBindingPath path;
    ValueLocation location;
    if (target.path.IsEmpty() || path.Assign(target.path.View()) != PropertyPathError::None) {
        return Written::Success(Bad);
    }

    if (auto found = ResolveValueLocation(types, lease.Value(), path.Path(), path.InstancedTypes(),
                                          location);
        !found) {
        return Explain(found.Error(), Bad);
    }

    if ((location.Flags() & ClosedFieldFlags) != 0) {
        return Written::Success(Bad);
    }

    auto loading = types.AcquireValueType(type.settings().id, TypeKind::Struct);
    InstancedStruct<> settings;
    if (!loading) {
        return Written::Failure(loading.Error());
    }

    if (auto made = settings.Emplace(Move(loading.Value()), objects_.ObjectAllocator()); !made) {
        return Written::Failure(made.Error());
    }

    const Span<const uint8> record = node.properties.bytes.View();
    if (!record.IsEmpty()) {
        if (auto loaded = LoadStructRecord(allocator_, objects_, access_, record, lease.Value(),
                                           settings.Data());
            !loaded) {
            return Explain(loaded.Error(), PlantGraphProblemKind::BadSettings);
        }
    }

    void* const field = ResolveValueSteps(location.Steps(), settings.Data());
    if (field == nullptr) {
        return Written::Success(Bad);
    }

    auto written = WriteField(value, target, location, field);
    if (!written) {
        return Explain(written.Error(), Bad);
    }

    if (!written.Value()) {
        return Written::Success(Bad);
    }

    auto saved = SaveStructRecord(node.properties.bytes.GetAllocator(), objects_, access_,
                                  lease.Value(), settings.Data());
    if (!saved) {
        return Written::Failure(saved.Error());
    }

    node.properties.bytes = Move(saved.Value());
    return Written::Success(PlantGraphProblemKind::None);
}

} // namespace rocks::plant
