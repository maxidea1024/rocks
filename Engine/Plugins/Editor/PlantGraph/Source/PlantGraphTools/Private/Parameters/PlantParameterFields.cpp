#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/EditorDisplayText.h>
#include <Object/InstancedStruct.h>
#include <Object/TypeRegistry.h>
#include <Object/ValueLocation.h>
#include <ObjectSerialization/StructRecord.h>
#include <PlantGraphTools/Parameters/PlantParameterFields.h>
#include <PropertyBinding/PropertyBindingPath.h>
#include <PropertyBinding/PropertyCopyRules.h>
#include <PropertyBinding/PropertyCopyValues.h>

namespace rocks::plant {

namespace {

// 사람이 고칠 수 없는 필드다.
constexpr uint32 UneditableFlags =
    static_cast<uint32>(FieldFlags::ReadOnly) | static_cast<uint32>(FieldFlags::Transient);

// 밖으로 낼 수 있는 형식인지다.
bool FindParameterType(const ValueType& value, PlantParameterType& out) noexcept {
    switch (value.kind) {
    case ValueKind::Float32:
    case ValueKind::Float64:
        out = PlantParameterType::Number;
        return true;
    case ValueKind::UInt8:
    case ValueKind::Int32:
    case ValueKind::UInt32:
    case ValueKind::Int64:
        out = PlantParameterType::Integer;
        return true;
    case ValueKind::Bool:
        out = PlantParameterType::Toggle;
        return true;
    case ValueKind::SoftObjectReference:
        out = PlantParameterType::Mesh;
        if (value.type == GeneratedType<StaticMesh>::Id()) {
            return true;
        }

        out = PlantParameterType::Material;
        return value.type == GeneratedType<MaterialBase>::Id() ||
               value.type == GeneratedType<MaterialInstance>::Id();
    default:
        return false;
    }
}

bool ReadLimit(const EditNumber& number, double& out) noexcept {
    switch (number.kind) {
    case EditNumber::Kind::None:
        return false;
    case EditNumber::Kind::Int:
        out = static_cast<double>(number.integer);
        return true;
    case EditNumber::Kind::UInt:
        out = static_cast<double>(number.unsignedValue);
        return true;
    case EditNumber::Kind::Float:
        out = number.real;
        return true;
    }

    return false;
}

StringView ToolNameOf(const FieldSchema& field) noexcept {
    const Span<const char> name = field.toolName.IsEmpty() ? field.name : field.toolName;
    return StringView(name.Data(), name.Size());
}

// 지금 들어가 있는 자리다. 안쪽 묶음을 나오면 되돌린다.
struct FieldWalk {
    Result<void> Visit(TypeId settings) noexcept {
        auto lease = types.AcquireValueType(settings, TypeKind::Struct);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        for (const FieldSchema& field : lease.Value().Schema().fields) {
            if (field.editor == nullptr || field.editor->exposure != EditExposure::Edit ||
                (field.flags & UneditableFlags) != 0) {
                continue;
            }

            if (auto visited = VisitField(field); !visited) {
                return visited;
            }
        }

        return Result<void>::Success();
    }

    Result<void> VisitField(const FieldSchema& field) noexcept {
        PropertyBindingSegment segment;
        segment.field = field.id;
        String parent(out.GetAllocator());
        auto entered = parent.TryAssign(path.View());
        entered = entered ? segments.TryPushBack(segment) : Move(entered);
        if (entered && !parent.IsEmpty()) {
            entered = path.TryAppend(".");
        }

        entered = entered ? path.TryAppend(ToolNameOf(field)) : Move(entered);
        if (entered) {
            entered =
                field.value.kind == ValueKind::Struct ? Visit(field.value.type) : AddField(field);
        }

        if (!entered) {
            return entered;
        }

        path = Move(parent);
        return segments.TryRemoveAt(segments.Size() - 1);
    }

    Result<void> AddField(const FieldSchema& field) noexcept {
        PlantParameterField found(out.GetAllocator());
        if (!FindParameterType(field.value, found.type)) {
            return Result<void>::Success();
        }

        const EditSliderRange slider = EffectiveSliderRange(*field.editor);
        found.hasMinimum = ReadLimit(slider.low, found.minimum);
        found.hasMaximum = ReadLimit(slider.high, found.maximum);
        auto made = FieldDisplayNameSource(field, found.name);
        made = made ? found.path.TryAssign(path.View()) : Move(made);
        made = made ? found.segments.TryAppend(segments.View()) : Move(made);
        return made ? out.TryPushBack(Move(found)) : Move(made);
    }

    TypeRegistry& types;
    Array<PlantParameterField>& out;
    Array<PropertyBindingSegment> segments;
    String path;
};

// 범위가 없는 쪽을 지금 값이 들도록 정한다.
void FillRange(const PlantParameterField& field, PlantGraphParameter& out) noexcept {
    const double wide = out.number * 2.0;
    out.minimum = field.hasMinimum ? field.minimum : math::Min(0.0, wide);
    out.maximum = field.hasMaximum ? field.maximum : math::Max(1.0, wide);
    // 슬라이더의 범위는 적을 수 있는 값보다 좁을 수 있다.
    out.minimum = math::Min(out.minimum, out.number);
    out.maximum = math::Max(out.maximum, out.number);
}

Result<void> ReadValue(const ValueLocation& location, void* value,
                       PlantGraphParameter& out) noexcept {
    switch (out.type) {
    case PlantParameterType::Number:
    case PlantParameterType::Integer:
        if (!PropertyCopyRules::CanPromote(location.Kind(), ValueKind::Float64)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        PropertyCopyValues::Promote(location.Kind(), value, ValueKind::Float64, &out.number);
        return Result<void>::Success();
    case PlantParameterType::Toggle: {
        const bool isOn =
            location.IsBit() ? location.ReadBit()(value) : *static_cast<const bool*>(value);
        out.number = isOn ? 1.0 : 0.0;
        return Result<void>::Success();
    }
    case PlantParameterType::Mesh: {
        const auto& mesh = *static_cast<const SoftObjectRef<StaticMesh>*>(value);
        return out.object.TryAssign(mesh.asset, mesh.objectPath.View());
    }
    case PlantParameterType::Material:
        break;
    }

    if (location.TargetType() == GeneratedType<MaterialInstance>::Id()) {
        const auto& material = *static_cast<const SoftObjectRef<MaterialInstance>*>(value);
        return out.object.TryAssign(material.asset, material.objectPath.View());
    }

    const auto& material = *static_cast<const SoftObjectRef<MaterialBase>*>(value);
    return out.object.TryAssign(material.asset, material.objectPath.View());
}

} // namespace

Result<void> ListPlantParameterFields(TypeRegistry& types, TypeId settings,
                                      Array<PlantParameterField>& out) noexcept {
    FieldWalk walk{types, out, Array<PropertyBindingSegment>(out.GetAllocator()),
                   String(out.GetAllocator())};
    return walk.Visit(settings);
}

Result<void> FillPlantParameter(Allocator& allocator, ObjectRegistry& objects,
                                const ObjectAccessContext& access, TypeId settings,
                                const nodegraph::GraphNode& node, const PlantParameterField& field,
                                PlantGraphParameter& out) noexcept {
    TypeRegistry& types = objects.Types();
    auto lease = types.AcquireValueType(settings, TypeKind::Struct);
    auto kept = types.AcquireValueType(settings, TypeKind::Struct);
    auto id = TryNewGuid();
    if (!lease || !kept || !id) {
        return Result<void>::Failure(!lease ? lease.Error() : !kept ? kept.Error() : id.Error());
    }

    InstancedStruct<> value;
    auto read = value.Emplace(Move(kept.Value()), objects.ObjectAllocator());
    const Span<const uint8> record = node.properties.bytes.View();
    if (read && !record.IsEmpty()) {
        read = LoadStructRecord(allocator, objects, access, record, lease.Value(), value.Data());
    }

    PropertyBindingPath path;
    ValueLocation location;
    if (read && path.Assign(field.segments.View()) != PropertyPathError::None) {
        read = Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (read) {
        read = ResolveValueLocation(types, lease.Value(), path.Path(), path.InstancedTypes(),
                                    location);
    }

    if (!read) {
        return read;
    }

    out.id = id.Value();
    out.type = field.type;
    if (auto copied = ReadValue(location, ResolveValueSteps(location.Steps(), value.Data()), out);
        !copied) {
        return copied;
    }

    FillRange(field, out);
    if (auto named = out.name.TryAssign(field.name.View()); !named) {
        return named;
    }

    PlantParameterTarget target(out.targets.GetAllocator());
    target.node = node.id;
    target.atMinimum = out.minimum;
    target.atMaximum = out.maximum;
    if (auto added = target.path.TryAppend(field.segments.View()); !added) {
        return added;
    }

    out.targets.Clear();
    return out.targets.TryPushBack(Move(target));
}

} // namespace rocks::plant
