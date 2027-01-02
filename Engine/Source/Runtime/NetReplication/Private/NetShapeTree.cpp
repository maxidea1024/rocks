#include "NetShapeTree.h"

#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/RuntimeTypeOps.h>

namespace rocks::net {
namespace {

// 타입 하나가 가질 수 있는 모양 수다. 상태 상한(64 KiB)에 걸릴 타입이 나무를 다 펼치기 전에
// 멈추게 한다.
constexpr usize MaxShapes = 16 * 1024;

// CoreTypeBindings가 준 안정 ID로 알아본다. NativeTypeKey는 모듈을 DLL로 나누는 빌드에서 모듈마다
// 달라 쓸 수 없다.
NetMathType MathTypeOf(const TypeId& type) noexcept {
    struct Entry {
        TypeId type;
        NetMathType math;
    };

    constexpr Entry Entries[] = {{TypeIdOf<Vec3>(), NetMathType::Vec3},
                                 {TypeIdOf<Vec3d>(), NetMathType::Vec3d},
                                 {TypeIdOf<Quat>(), NetMathType::Quat},
                                 {TypeIdOf<Quatd>(), NetMathType::Quatd},
                                 {TypeIdOf<Rotator<float>>(), NetMathType::Rotator},
                                 {TypeIdOf<Rotator<double>>(), NetMathType::Rotatord},
                                 {TypeIdOf<Transform>(), NetMathType::Transform}};
    for (const Entry& entry : Entries) {
        if (entry.type == type) {
            return entry.math;
        }
    }

    return NetMathType::None;
}

StringView TextOf(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

} // namespace

NetShapeTree::NetShapeTree(Allocator& allocator) noexcept
    : allocator_(&allocator), storage_(allocator), types_(allocator) {
}

Span<const NetValueShape> NetShapeTree::Fields() const noexcept {
    return fields_;
}

Result<void> NetShapeTree::Fail(ErrorCode error, const char* reason) noexcept {
    failure_->reason = reason;
    return Result<void>::Failure(error);
}

Result<NetShapeTree::Shapes> NetShapeTree::MakeShapes(usize count) noexcept {
    total_ += count;
    if (total_ > MaxShapes) {
        failure_->reason = "the replicated values have too many nested members";
        return Result<Shapes>::Failure(ErrorCode::CapacityExceeded);
    }

    Shapes shapes(*allocator_);
    if (auto sized = shapes.TryResize(count); !sized) {
        return Result<Shapes>::Failure(sized.Error());
    }

    return Result<Shapes>::Success(Move(shapes));
}

Result<Span<const NetValueShape>> NetShapeTree::Keep(Shapes shapes) noexcept {
    const Span<const NetValueShape> kept = shapes.View();
    if (auto added = storage_.TryPushBack(Move(shapes)); !added) {
        return Result<Span<const NetValueShape>>::Failure(added.Error());
    }

    return Result<Span<const NetValueShape>>::Success(kept);
}

Result<void> NetShapeTree::Build(const TypeLease& type, NetSchemaFailure& failure) noexcept {
    failure_ = &failure;
    auto shapes = MakeShapes(type.NetFieldCount());
    if (!shapes) {
        return Result<void>::Failure(shapes.Error());
    }

    for (uint32 number = 0; number < type.NetFieldCount(); ++number) {
        const usize index = type.NetFieldAt(number);
        const FieldSchema& schema = type.Schema().fields[index];
        failure.field = NetFieldName(schema);
        failure.member = StringView();
        const RuntimeFieldOps* ops = type.FieldOps(index);
        const Source source{schema,
                            ops != nullptr ? ops->container : nullptr,
                            ops != nullptr ? ops->assignReference : nullptr,
                            type.FieldEnum(index),
                            type.FieldKeyEnum(index),
                            type.FieldStruct(index)};
        if (auto filled = Fill(shapes.Value()[number], source); !filled) {
            return filled;
        }
    }

    auto kept = Keep(Move(shapes.Value()));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    failure = {};
    fields_ = kept.Value();
    return Result<void>::Success();
}

Result<void> NetShapeTree::BuildArguments(const TypeLease& type, uint32 rpc,
                                          NetSchemaFailure& failure) noexcept {
    failure_ = &failure;
    const FunctionSchema& function = type.NetRpcAt(rpc);
    const RuntimeFunctionOps& ops = type.NetRpcOps(rpc);
    const usize count = function.parameters.Size();
    auto shapes = MakeShapes(count);
    if (!shapes) {
        return Result<void>::Failure(shapes.Error());
    }

    if (auto reserved = types_.TryReserve(count * 2); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        const ParameterSchema& parameter = function.parameters[index];
        NetValueShape& shape = shapes.Value()[index];
        failure.field = TextOf(parameter.name);
        failure.member = StringView();
        if (auto filled = FillArgument(shape, type, parameter, ops.parameters[index]); !filled) {
            return filled;
        }

        shape.id = Guid{0, index + 1};
    }

    auto kept = Keep(Move(shapes.Value()));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    failure = {};
    fields_ = kept.Value();
    return Result<void>::Success();
}

Result<void> NetShapeTree::BuildInput(const TypeLease& type, NetSchemaFailure& failure) noexcept {
    static constexpr FieldNetMeta Split{.split = true};
    failure_ = &failure;
    auto shapes = MakeShapes(1);
    if (!shapes) {
        return Result<void>::Failure(shapes.Error());
    }

    NetValueShape& shape = shapes.Value()[0];
    shape.id = type.Id();
    shape.name = NetTypeName(type);
    shape.kind = ValueKind::Struct;
    shape.type = type.Id();
    shape.net = &Split;
    failure.field = shape.name;
    if (auto filled = FillStruct(shape, type.Struct()); !filled) {
        return filled;
    }

    auto kept = Keep(Move(shapes.Value()));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    failure = {};
    fields_ = kept.Value();
    return Result<void>::Success();
}

Array<TypeLease> NetShapeTree::TakeTypes() noexcept {
    return Move(types_);
}

Result<const TypeLease*> NetShapeTree::OpenValueType(const TypeLease& type,
                                                     const ValueType& value) noexcept {
    using Opened = Result<const TypeLease*>;
    if (value.kind != ValueKind::Enum && value.kind != ValueKind::Struct) {
        return Opened::Success(nullptr);
    }

    auto lease = type.AcquireValueType(
        value.type, value.kind == ValueKind::Enum ? TypeKind::Enum : TypeKind::Struct);
    if (!lease) {
        failure_->reason = "the type of the argument is not registered";
        return Opened::Failure(ErrorCode::InvalidArgument);
    }

    if (auto added = types_.TryPushBack(Move(lease.Value())); !added) {
        return Opened::Failure(added.Error());
    }

    return Opened::Success(&types_[types_.Size() - 1]);
}

Result<void> NetShapeTree::FillArgument(NetValueShape& shape, const TypeLease& type,
                                        const ParameterSchema& parameter,
                                        const RuntimeParameterOps& ops) noexcept {
    if (ops.container != nullptr && ops.container->identity != RuntimeElementIdentity::None) {
        return Fail(ErrorCode::Unsupported,
                    "NetArray, NetList, NetMap and NetSet must be replicated fields");
    }

    const bool holdsElements = parameter.element.kind != ValueKind::Opaque;
    auto value = OpenValueType(type, holdsElements ? parameter.element : parameter.value);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    auto key = OpenValueType(type, parameter.key);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    FieldSchema schema;
    schema.name = parameter.name;
    schema.value = parameter.value;
    schema.element = parameter.element;
    schema.key = parameter.key;
    schema.maxElements = parameter.maxElements;
    schema.net = parameter.net;
    const TypeLease* opened = value.Value();
    const bool isStruct = opened != nullptr && opened->Kind() == TypeKind::Struct;
    const Source source{schema,
                        ops.container,
                        nullptr,
                        opened != nullptr && !isStruct ? &opened->Enum() : nullptr,
                        key.Value() != nullptr ? &key.Value()->Enum() : nullptr,
                        isStruct ? opened->Struct() : StructView{}};
    return Fill(shape, source);
}

Result<void> NetShapeTree::Fill(NetValueShape& shape, const Source& source) noexcept {
    const FieldSchema& schema = source.schema;
    shape.id = schema.id;
    shape.name = NetFieldName(schema);
    shape.kind = schema.value.kind;
    shape.type = schema.value.type;
    shape.net = schema.net;
    shape.assignReference = source.assignReference;
    const bool isContainer = shape.kind == ValueKind::Array || shape.kind == ValueKind::Set ||
                             shape.kind == ValueKind::Map || shape.kind == ValueKind::Optional ||
                             shape.kind == ValueKind::StaticArray;
    if (!isContainer) {
        shape.enumeration = source.enumeration;
        return shape.kind == ValueKind::Struct ? FillStruct(shape, source.structure)
                                               : Result<void>::Success();
    }

    if (source.container == nullptr) {
        return Fail(ErrorCode::Unsupported, "this container has no value operations");
    }

    const bool isMap = shape.kind == ValueKind::Map;
    auto parts = MakeShapes(isMap ? 2 : 1);
    if (!parts) {
        return Result<void>::Failure(parts.Error());
    }

    if (isMap) {
        NetValueShape& key = parts.Value()[0];
        key.kind = schema.key.kind;
        key.type = schema.key.type;
        key.enumeration = source.keyEnumeration;
    }

    NetValueShape& element = parts.Value()[isMap ? 1 : 0];
    element.kind = schema.element.kind;
    element.type = schema.element.type;
    element.enumeration = source.enumeration;
    if (element.kind == ValueKind::Struct) {
        if (auto filled = FillStruct(element, source.structure); !filled) {
            return filled;
        }
    }

    auto kept = Keep(Move(parts.Value()));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    shape.container = source.container;
    shape.children = kept.Value();
    if (shape.kind == ValueKind::StaticArray) {
        shape.elementCount = schema.maxElements;
    } else {
        shape.maxElements = schema.maxElements;
    }

    return Result<void>::Success();
}

Result<void> NetShapeTree::FillStruct(NetValueShape& shape, const StructView& structure) noexcept {
    if (structure.IsEmpty()) {
        return Fail(ErrorCode::InvalidArgument, "the struct type is not registered");
    }

    shape.math = MathTypeOf(structure.Schema().id);
    if (shape.math != NetMathType::None && shape.math != NetMathType::Transform) {
        return Result<void>::Success();
    }

    // 펼치면 끝나지 않는다.
    if (structure.ContainsSelfReference()) {
        return Fail(ErrorCode::Unsupported, "a struct that contains itself cannot be replicated");
    }

    const Span<const FieldSchema> members = structure.Schema().fields;
    // 에디터 데이터가 있는 빌드와 없는 빌드가 접속할 수 있으므로 EditorOnly 멤버는 싣지 않는다.
    usize count = 0;
    for (const FieldSchema& member : members) {
        count += HasFlag(member.flags, FieldFlags::EditorOnly) ? 0 : 1;
    }

    auto shapes = MakeShapes(count);
    if (!shapes) {
        return Result<void>::Failure(shapes.Error());
    }

    // Transform의 멤버는 NetSchema가 순서로 알아본다. 나머지는 표 순서다.
    constexpr StringView TransformMembers[] = {"rotation", "translation", "scale"};
    usize next = 0;
    for (usize index = 0; index < members.Size(); ++index) {
        const FieldSchema& member = members[index];
        if (HasFlag(member.flags, FieldFlags::EditorOnly)) {
            continue;
        }

        usize position = next++;
        if (shape.math == NetMathType::Transform) {
            position = 0;
            while (position < count && position < 3 &&
                   !(TransformMembers[position] == TextOf(member.name))) {
                ++position;
            }

            if (position >= count || position >= 3) {
                return Fail(ErrorCode::InvalidArgument, "the transform has unknown members");
            }
        }

        failure_->member = NetFieldName(member);
        const RuntimeStructFieldOps& ops = structure.FieldOps(index);
        if (ops.address == nullptr) {
            return Fail(ErrorCode::Unsupported,
                        "a struct with a bitfield or a member without an address cannot be "
                        "replicated");
        }

        NetValueShape& target = shapes.Value()[position];
        const Source source{member,
                            ops.container,
                            ops.assignReference,
                            structure.FieldEnum(index),
                            structure.FieldKeyEnum(index),
                            structure.FieldStruct(index)};
        if (auto filled = Fill(target, source); !filled) {
            return filled;
        }

        target.address = ops.address;
    }

    auto kept = Keep(Move(shapes.Value()));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    shape.children = kept.Value();
    return Result<void>::Success();
}

} // namespace rocks::net
