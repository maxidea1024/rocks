#include "NetSchemaBuilder.h"

#include "NetRealCell.h"
#include "NetScalarCell.h"
#include "NetValueOps.h"

namespace rocks::net {
namespace {

constexpr FieldNetMeta DefaultMeta{};

// 등록된 struct의 중첩 한도보다 넉넉하다. 손으로 만든 모양이 스스로를 가리키는 실수를 막는다.
constexpr uint32 MaxShapeDepth = 64;

constexpr usize TransformMemberCount = 3;

// 값을 줄이는 지정자가 하나라도 있는지다.
bool HasValueSpecifier(const FieldNetMeta& meta) noexcept {
    return meta.quantize != NetQuantizeMode::Default || meta.hasRange || meta.precision != 0.0 ||
           meta.componentBits != 0 || meta.maxCount != 0 || meta.maxElementBytes != 0;
}

bool HasFieldSpecifier(const FieldNetMeta& meta) noexcept {
    return meta.condition != NetFieldCondition::None || meta.predicted || meta.atViewTime ||
           meta.split || meta.delta || !meta.group.IsEmpty();
}

uint32 AlignUp(uint32 value, uint32 alignment) noexcept {
    return (value + alignment - 1) / alignment * alignment;
}

bool IsKeyed(const NetValueShape& shape) noexcept {
    return shape.container != nullptr && shape.container->identity != RuntimeElementIdentity::None;
}

NetValueForm FormOf(const NetValueShape& shape) noexcept {
    switch (shape.math) {
    case NetMathType::Vec3:
    case NetMathType::Vec3d:
        return NetValueForm::Vector;
    case NetMathType::Quat:
    case NetMathType::Quatd:
        return NetValueForm::Rotation;
    case NetMathType::Rotator:
    case NetMathType::Rotatord:
        return NetValueForm::Angles;
    case NetMathType::Transform:
        return NetValueForm::Struct;
    case NetMathType::None:
        break;
    }

    switch (shape.kind) {
    case ValueKind::Bool:
        return NetValueForm::Bool;
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
        return NetValueForm::Integer;
    case ValueKind::Float32:
    case ValueKind::Float64:
        return NetValueForm::Real;
    case ValueKind::Guid:
        return NetValueForm::Guid;
    case ValueKind::Utf8String:
        return NetValueForm::String;
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
        return NetValueForm::Object;
    case ValueKind::Enum:
        return NetValueForm::Enumeration;
    case ValueKind::Struct:
        return NetValueForm::Struct;
    case ValueKind::Array:
        return IsKeyed(shape) ? NetValueForm::KeyedMap : NetValueForm::List;
    case ValueKind::AssetId:
        return NetValueForm::Asset;
    case ValueKind::SoftObjectReference:
        return NetValueForm::SoftObject;
    case ValueKind::Name:
        return NetValueForm::Name;
    case ValueKind::ClassReference:
        return NetValueForm::Class;
    case ValueKind::Optional:
        return NetValueForm::Optional;
    case ValueKind::Map:
        return IsKeyed(shape) ? NetValueForm::KeyedMap : NetValueForm::Map;
    case ValueKind::Set:
        return IsKeyed(shape) ? NetValueForm::KeyedSet : NetValueForm::Set;
    case ValueKind::StaticArray:
        return NetValueForm::FixedArray;
    case ValueKind::Text:
        return NetValueForm::Text;
    case ValueKind::Opaque:
    case ValueKind::Digest256:
    case ValueKind::InstancedStruct:
    case ValueKind::PropertyBag:
        break;
    }

    return NetValueForm::None;
}

// NetArray·NetList 원소의 ID다.
constexpr NetValueShape ElementIdShape{.kind = ValueKind::UInt32};

constexpr bool IsContainerForm(NetValueForm form) noexcept {
    return form >= NetValueForm::List;
}

constexpr bool IsKeyForm(NetValueForm form) noexcept {
    switch (form) {
    case NetValueForm::Bool:
    case NetValueForm::Integer:
    case NetValueForm::RangedInteger:
    case NetValueForm::Enumeration:
    case NetValueForm::Guid:
    case NetValueForm::Name:
    case NetValueForm::String:
    case NetValueForm::Asset:
    case NetValueForm::Class:
    case NetValueForm::SoftObject:
        return true;
    default:
        return false;
    }
}

// 강한 참조는 Registry를 거쳐 써야 한다. 그 함수가 없는데 handle만 덮어쓰면 GC가 대상을 놓친다.
constexpr const char* MissingReferenceWrite =
    "this strong reference has no registry write function";

bool HasReferenceWrite(const NetValueShape& shape) noexcept {
    return shape.kind != ValueKind::ObjectReference || shape.assignReference != nullptr;
}

void SetCell(NetValueNode& node, uint32 size, uint32 alignment, uint64 maxBits) noexcept {
    node.stateSize = size;
    node.stateAlignment = alignment;
    node.maxBits = maxBits;
}

template <class T>
void SetCell(NetValueNode& node, uint64 maxBits) noexcept {
    SetCell(node, sizeof(T), alignof(T), maxBits);
}

// 가변 길이 정수의 최대 bit 수다.
uint64 MaxVarIntBits(uint32 valueBits) noexcept {
    const uint32 groups = (valueBits + NetVarIntGroupBits - 1) / NetVarIntGroupBits;
    return uint64{groups} * (NetVarIntGroupBits + 1);
}

} // namespace

Result<void> NetSchemaBuilder::Fail(ErrorCode error, const char* reason) noexcept {
    failure_.reason = reason;
    return Result<void>::Failure(error);
}

Result<void> NetSchemaBuilder::CheckContainer(uint64 maxBits, bool holdsText) noexcept {
    if (arguments_) {
        return maxBits <= NetMaxArgumentBits
                   ? Result<void>::Success()
                   : Fail(
                         ErrorCode::CapacityExceeded,
                         holdsText
                             ? "the container can need more than 524288 bits; lower NetMaxCount or "
                               "NetMaxElementBytes (a string counts as 1024 bytes without it)"
                             : "the container can need more than 524288 bits; lower NetMaxCount or "
                               "reduce the element");
    }

    return maxBits <= NetMaxContainerBits
               ? Result<void>::Success()
               : Fail(ErrorCode::CapacityExceeded,
                      holdsText
                          ? "the container can need more than 16384 bits; lower NetMaxCount or "
                            "NetMaxElementBytes (a string counts as 1024 bytes without it)"
                          : "the container can need more than 16384 bits; lower NetMaxCount or "
                            "reduce the element");
}

Result<void> NetSchemaBuilder::Build(const NetSchemaSource& source) noexcept {
    arguments_ = source.arguments;
    schema_.type_ = source.type;
    numberedObjects_ = source.numberedObjects;
    if (auto named = schema_.name_.TryAssign(source.name); !named) {
        return named;
    }

    for (usize index = 0; index < source.fields.Size(); ++index) {
        failure_.field = source.fields[index].name;
        failure_.member = StringView();
        if (auto added = AddSourceField(source.fields[index], static_cast<uint32>(index)); !added) {
            return added;
        }
    }

    failure_.field = StringView();
    failure_.member = StringView();
    schema_.stateSize_ =
        AlignUp(static_cast<uint32>(schema_.stateSize_), static_cast<uint32>(NetStateAlignment));
    // 필드 이름을 한곳에 모은다. 입력의 이름은 만드는 동안만 유효하다.
    for (const NetSchemaField& field : schema_.fields_) {
        if (auto appended = schema_.fieldNames_.TryAppend(field.name); !appended) {
            return appended;
        }
    }

    for (const NetValueNode& node : schema_.nodes_) {
        if (auto appended = schema_.fieldNames_.TryAppend(node.name); !appended) {
            return appended;
        }
    }

    usize offset = 0;
    const auto takeName = [&](StringView& name) noexcept {
        name = schema_.fieldNames_.View().SliceBytes(offset, name.ByteCount());
        offset += name.ByteCount();
    };
    for (NetSchemaField& field : schema_.fields_) {
        takeName(field.name);
    }

    for (NetValueNode& node : schema_.nodes_) {
        takeName(node.name);
    }

    return schema_.counters_.TryResize(schema_.fields_.Size() * NetSchema::CounterCount);
}

Result<void> NetSchemaBuilder::AddSourceField(const NetValueShape& shape, uint32 source) noexcept {
    const FieldNetMeta& meta = shape.net != nullptr ? *shape.net : DefaultMeta;
    if (meta.predicted &&
        (meta.condition == NetFieldCondition::SkipOwner ||
         meta.condition == NetFieldCondition::InitialOnly || !meta.group.IsEmpty())) {
        return Fail(ErrorCode::InvalidArgument,
                    "a predicted field must reach the controlling connection");
    }

    if (meta.atViewTime && meta.condition == NetFieldCondition::InitialOnly) {
        return Fail(ErrorCode::InvalidArgument,
                    "a field that never changes cannot wait for its view time");
    }

    if (!meta.split) {
        return AddField(FieldInput{shape, meta, meta, source, nullptr});
    }

    if (meta.delta) {
        return Fail(ErrorCode::InvalidArgument, "NetDelta cannot be combined with NetSplit");
    }

    if (shape.kind != ValueKind::Struct || FormOf(shape) != NetValueForm::Struct) {
        return Fail(ErrorCode::InvalidArgument, "NetSplit needs a struct with members");
    }

    if (shape.math != NetMathType::None || HasValueSpecifier(meta)) {
        return Fail(ErrorCode::InvalidArgument,
                    "a split struct takes its value specifiers from the members");
    }

    for (const NetValueShape& member : shape.children) {
        failure_.member = member.name;
        const FieldNetMeta& valueMeta = member.net != nullptr ? *member.net : DefaultMeta;
        if (IsKeyedForm(FormOf(member))) {
            return Fail(ErrorCode::Unsupported,
                        "NetArray, NetList, NetMap and NetSet must be replicated fields");
        }

        if (member.address == nullptr || HasFieldSpecifier(valueMeta)) {
            return Fail(ErrorCode::InvalidArgument,
                        "a struct member needs an address and no field specifiers");
        }

        if (auto added = AddField(FieldInput{member, meta, valueMeta, source, member.address});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> NetSchemaBuilder::AddField(const FieldInput& input) noexcept {
    if (schema_.fields_.Size() == NetMaxSchemaFields) {
        return Fail(ErrorCode::CapacityExceeded, "a replicated type can have 256 fields");
    }

    for (const NetSchemaField& other : schema_.fields_) {
        // 서로 다른 필드가 나눈 같은 struct의 멤버 ID는 겹쳐도 된다.
        if (other.id == input.shape.id &&
            (other.source == input.source ||
             (other.memberAddress == nullptr && input.memberAddress == nullptr))) {
            return Fail(ErrorCode::InvalidArgument, "the field id is used twice");
        }
    }

    NetSchemaField field;
    field.id = input.shape.id;
    field.name = input.shape.name;
    field.source = input.source;
    field.memberAddress = input.memberAddress;
    field.condition = input.meta.condition;
    field.group = NetSchemaField::NoGroup;
    field.predicted = input.meta.predicted;
    if (!input.meta.group.IsEmpty()) {
        auto group = FindOrAddGroup(StringView(input.meta.group.Data(), input.meta.group.Size()));
        if (!group) {
            return Result<void>::Failure(group.Error());
        }

        field.group = group.Value();
    }

    field.node = static_cast<uint32>(schema_.nodes_.Size());
    if (auto added = schema_.nodes_.TryPushBack(NetValueNode{}); !added) {
        return added;
    }

    if (auto built = BuildNode(field.node, input.shape, input.valueMeta, field.predicted, 0);
        !built) {
        return built;
    }

    if (!HasReferenceWrite(input.shape)) {
        return Fail(ErrorCode::Unsupported, MissingReferenceWrite);
    }

    if (input.meta.delta) {
        if (auto added = AddUnits(field); !added) {
            return added;
        }
    }

    NetValueNode& node = schema_.nodes_[field.node];
    node.stateOffset = AlignUp(static_cast<uint32>(schema_.stateSize_), node.stateAlignment);
    if (uint64{node.stateOffset} + node.stateSize > NetMaxStateBytes) {
        return Fail(ErrorCode::CapacityExceeded, "the replicated state is larger than 64 KiB");
    }

    schema_.stateSize_ = usize{node.stateOffset} + node.stateSize;
    const usize index = schema_.fields_.Size();
    bool isPlain = node.isPlain && node.stateSize <= NetPlainStateBytes && index < 64;
    if (isPlain && field.unitCount != 0) {
        // 바뀐 단위를 나르는 자리가 정해져 있다.
        isPlain = plainDeltas_ < NetMaxPlainDeltaFields;
        field.plainDelta =
            isPlain ? static_cast<uint8>(plainDeltas_++) : NetSchemaField::NoPlainDelta;
    }

    if (auto added = schema_.fields_.TryPushBack(field); !added) {
        return added;
    }

    if (isPlain) {
        schema_.plainFields_ |= uint64{1} << index;
    }

    if (field.condition == NetFieldCondition::InitialOnly) {
        schema_.initialFields_.Set(index);
    }

    if (field.condition == NetFieldCondition::None ||
        field.condition == NetFieldCondition::OwnerOnly) {
        schema_.ownerFields_.Set(index);
    }

    if (field.condition == NetFieldCondition::None ||
        field.condition == NetFieldCondition::SkipOwner) {
        schema_.otherFields_.Set(index);
    }

    if (field.predicted) {
        schema_.predictedFields_.Set(index);
        schema_.predictedBits_ += schema_.nodes_[field.node].maxBits;
        if (schema_.nodes_[field.node].isRounded) {
            schema_.roundedFields_.Set(index);
        }
    }

    if (input.meta.atViewTime) {
        schema_.viewTimeFields_.Set(index);
    }

    if (field.group != NetSchemaField::NoGroup) {
        schema_.groupFields_[field.group].Set(index);
    }

    return Result<void>::Success();
}

Result<void> NetSchemaBuilder::AddUnits(NetSchemaField& field) noexcept {
    const NetValueNode& node = schema_.nodes_[field.node];
    if (node.form != NetValueForm::Struct || node.math != NetMathType::None) {
        return Fail(ErrorCode::InvalidArgument, "NetDelta needs a struct with members");
    }

    constexpr uint32 None = NetMaxDeltaUnits;
    uint32 small = None;
    uint32 count = 0;
    // 상한을 넘으면 뒤의 것은 모두 마지막 단위다.
    const auto next = [&count]() noexcept {
        count += count < NetMaxDeltaUnits ? 1 : 0;
        return count - 1;
    };
    for (uint32 child = 0; child < node.childCount; ++child) {
        NetValueNode& member = schema_.nodes_[node.firstChild + child];
        const bool isSmall = member.maxBits <= NetSmallMemberBits;
        const uint32 unit = isSmall && small != None ? small : next();
        small = isSmall ? unit : small;
        member.unit = static_cast<uint8>(unit);
    }

    // 하나뿐이면 가를 것이 없다. 지정자가 없는 것과 같다.
    if (count > 1) {
        field.unitCount = static_cast<uint8>(count);
        field.firstUnit = schema_.unitCount_;
        schema_.unitCount_ += count;
    }

    return Result<void>::Success();
}

Result<uint8> NetSchemaBuilder::FindOrAddGroup(StringView name) noexcept {
    for (usize index = 0; index < schema_.groups_.Size(); ++index) {
        if (schema_.groups_[index].View() == name) {
            return Result<uint8>::Success(static_cast<uint8>(index));
        }
    }

    if (schema_.groups_.Size() == NetMaxSchemaGroups) {
        failure_.reason = "a replicated type can name 8 groups";
        return Result<uint8>::Failure(ErrorCode::CapacityExceeded);
    }

    String copy(schema_.groups_.GetAllocator());
    if (auto assigned = copy.TryAssign(name); !assigned) {
        return Result<uint8>::Failure(assigned.Error());
    }

    if (auto added = schema_.groups_.TryPushBack(Move(copy)); !added) {
        return Result<uint8>::Failure(added.Error());
    }

    return Result<uint8>::Success(static_cast<uint8>(schema_.groups_.Size() - 1));
}

Result<void> NetSchemaBuilder::AddChildren(uint32 index, usize count) noexcept {
    const usize first = schema_.nodes_.Size();
    if (auto sized = schema_.nodes_.TryResize(first + count); !sized) {
        return sized;
    }

    schema_.nodes_[index].firstChild = static_cast<uint32>(first);
    schema_.nodes_[index].childCount = static_cast<uint32>(count);
    return Result<void>::Success();
}

Result<void> NetSchemaBuilder::BuildNode(uint32 index, const NetValueShape& shape,
                                         const FieldNetMeta& meta, bool predicted,
                                         uint32 depth) noexcept {
    if (depth == MaxShapeDepth) {
        return Fail(ErrorCode::CapacityExceeded, "the value is nested too deeply");
    }

    NetValueNode& node = schema_.nodes_[index];
    node.form = FormOf(shape);
    node.math = shape.math;
    node.kind = shape.kind;
    node.id = shape.id;
    node.type = shape.type;
    node.enumeration = shape.enumeration;
    node.container = shape.container;
    node.address = shape.address;
    node.assignReference = shape.assignReference;

    const bool sized = node.form == NetValueForm::String || node.form == NetValueForm::Text ||
                       node.form == NetValueForm::List || node.form == NetValueForm::Set ||
                       node.form == NetValueForm::Map || IsKeyedForm(node.form);
    if (meta.maxCount != 0 && (!sized || meta.maxCount > NetMaxElementCount)) {
        return Fail(ErrorCode::InvalidArgument,
                    "NetMaxCount needs a string or a container and at most 65535");
    }

    if (meta.maxElementBytes != 0 &&
        (!IsContainerForm(node.form) || meta.maxElementBytes > NetMaxElementCount)) {
        return Fail(ErrorCode::InvalidArgument,
                    "NetMaxElementBytes needs a container of strings and at most 65535");
    }

    // 컨테이너는 원소가, struct는 멤버가 나머지 지정자를 본다.
    const bool real = node.form == NetValueForm::Real || node.form == NetValueForm::Vector ||
                      node.form == NetValueForm::Rotation || node.form == NetValueForm::Angles;
    const bool nested = IsContainerForm(node.form) || node.form == NetValueForm::Struct;
    if (!nested && !real &&
        (meta.quantize != NetQuantizeMode::Default || meta.precision != 0.0 ||
         meta.componentBits != 0 || (meta.hasRange && node.form != NetValueForm::Integer))) {
        return Fail(ErrorCode::InvalidArgument,
                    "this type does not take NetRange, NetPrecision, NetQuantize or NetBits");
    }

    switch (node.form) {
    case NetValueForm::None:
        return Fail(ErrorCode::Unsupported, "this type cannot be replicated");
    case NetValueForm::Bool:
        node.isPlain = true;
        SetCell<uint8>(node, 1);
        return Result<void>::Success();
    case NetValueForm::Integer:
    case NetValueForm::RangedInteger:
        node.isPlain = true;
        return BuildInteger(node, meta);
    case NetValueForm::Enumeration:
        node.isPlain = true;
        node.isRounded = true;
        return BuildEnumeration(node);
    case NetValueForm::Real:
    case NetValueForm::Vector:
    case NetValueForm::Rotation:
    case NetValueForm::Angles:
        node.isPlain = true;
        return BuildReal(node, meta, predicted);
    case NetValueForm::Guid:
        node.isPlain = true;
        SetCell<rocks::Guid>(node, uint64{2} * NetMaxFieldBits);
        return Result<void>::Success();
    case NetValueForm::Asset:
    case NetValueForm::Class:
        node.isPlain = true;
        SetCell<rocks::Guid>(node, NetMaxIdReferenceBits);
        return Result<void>::Success();
    case NetValueForm::Name:
        node.isPlain = true;
        SetCell<rocks::Name>(node, NetMaxReferenceBits);
        return Result<void>::Success();
    case NetValueForm::Object:
        node.isPlain = true;
        node.hasObjects = true;
        node.numberedObjects = numberedObjects_;
        SetCell<NetObjectReference>(node, NetMaxReferenceBits);
        return Result<void>::Success();
    case NetValueForm::String:
    case NetValueForm::Text:
        node.maxCount = meta.maxCount != 0 ? meta.maxCount : NetDefaultStringBytes;
        node.hasBlocks = true;
        SetCell<NetStateBlock*>(node, NetBitsForRange(node.maxCount) +
                                          uint64{node.maxCount} * NetBitsPerByte);
        return Result<void>::Success();
    case NetValueForm::SoftObject:
        node.maxCount = NetMaxSoftPathBytes;
        node.hasBlocks = true;
        SetCell<NetSoftCell>(node, 1 + NetMaxIdReferenceBits + NetBitsForRange(node.maxCount) +
                                       uint64{node.maxCount} * NetBitsPerByte);
        return Result<void>::Success();
    case NetValueForm::Struct:
        return BuildStruct(index, shape, meta, predicted, depth);
    case NetValueForm::List:
    case NetValueForm::Set:
    case NetValueForm::Map:
    case NetValueForm::Optional:
    case NetValueForm::FixedArray:
        return BuildContainer(index, shape, meta, predicted, depth);
    case NetValueForm::KeyedMap:
    case NetValueForm::KeyedSet:
        // 변경 순번은 필드 상태에 하나다. 메타 컴파일러도 막는다(RMC3506).
        if (depth != 0) {
            return Fail(ErrorCode::Unsupported,
                        "NetArray, NetList, NetMap and NetSet must be replicated fields");
        }

        return BuildContainer(index, shape, meta, predicted, depth);
    }

    return Result<void>::Success();
}

Result<void> NetSchemaBuilder::BuildInteger(NetValueNode& node, const FieldNetMeta& meta) noexcept {
    const uint32 bytes = scalar_cell::IntegerBytes(node.kind);
    if (!meta.hasRange) {
        SetCell(node, bytes, bytes,
                bytes == 1 ? NetBitsPerByte : MaxVarIntBits(bytes * NetBitsPerByte));
        return Result<void>::Success();
    }

    // 두 끝이 타입 안에 있는지다. 부호 있는 타입은 부호 bit를 뒤집으면 크기 순서가 부호 없는 정수와
    // 같아진다.
    const uint32 bits = bytes * NetBitsPerByte;
    const bool isSigned = scalar_cell::IsSignedInteger(node.kind);
    const uint64 typeSpan = NetLowBitMask(bits);
    const uint64 typeMinimum = isSigned ? uint64{0} - (uint64{1} << (bits - 1)) : 0;
    const uint64 offset = meta.integerMinimum - typeMinimum;
    if (meta.integerSpan == 0 || offset > typeSpan || meta.integerSpan > typeSpan - offset) {
        return Fail(ErrorCode::InvalidArgument,
                    "NetRange is empty or does not fit in the integer type");
    }

    node.form = NetValueForm::RangedInteger;
    node.isRounded = true;
    node.minimum = meta.integerMinimum;
    node.span = meta.integerSpan;
    const uint32 cell = scalar_cell::BytesForRange(node.span);
    SetCell(node, cell, cell, NetBitsForRange(node.span));
    return Result<void>::Success();
}

Result<Span<const int64>> NetSchemaBuilder::ListChoices(const EnumSchema& schema) noexcept {
    using Listed = Result<Span<const int64>>;
    Array<int64> values(*schema_.allocator_);
    for (const EnumeratorSchema& value : schema.values) {
        if (auto added = values.TryPushBack(value.value); !added) {
            return Listed::Failure(added.Error());
        }
    }

    values.Sort();
    usize count = 0;
    for (const int64 value : values) {
        if (count == 0 || values[count - 1] != value) {
            values[count++] = value;
        }
    }

    (void)values.TryResize(count); // 줄이기만 한다
    // 옮겨도 값이 있는 블록은 그대로다.
    const Span<const int64> listed = values.View();
    if (auto added = schema_.choices_.TryPushBack(Move(values)); !added) {
        return Listed::Failure(added.Error());
    }

    return Listed::Success(listed);
}

Result<void> NetSchemaBuilder::BuildEnumeration(NetValueNode& node) noexcept {
    const EnumSchema* schema = node.enumeration;
    if (schema == nullptr || schema->values.IsEmpty() ||
        scalar_cell::IntegerBytes(schema->underlying) == 0) {
        return Fail(ErrorCode::InvalidArgument, "the enum schema is missing or empty");
    }

    if (HasFlag(schema->flags, EnumFlags::Flags)) {
        // 선언한 bit의 합까지다.
        int64 highest = 0;
        for (const EnumeratorSchema& value : schema->values) {
            highest |= value.value;
        }

        if (highest < 0) {
            return Fail(ErrorCode::InvalidArgument, "a flags enum has a negative value");
        }

        node.span = static_cast<uint64>(highest);
    } else {
        auto listed = ListChoices(*schema);
        if (!listed) {
            return Result<void>::Failure(listed.Error());
        }

        node.choices = listed.Value();
        node.span = node.choices.Size() - 1;
    }

    const uint32 cell = scalar_cell::BytesForRange(node.span);
    SetCell(node, cell, cell, NetBitsForRange(node.span));
    return Result<void>::Success();
}

Result<void> NetSchemaBuilder::BuildReal(NetValueNode& node, const FieldNetMeta& meta,
                                         bool predicted) noexcept {
    const bool vector = node.form == NetValueForm::Vector;
    const bool scalar = node.form == NetValueForm::Real;
    const bool full = meta.quantize == NetQuantizeMode::Full;
    const bool direction = meta.quantize == NetQuantizeMode::Direction;
    const bool scale = meta.quantize == NetQuantizeMode::Scale;
    if (meta.hasRange && (!scalar || meta.precision == 0.0)) {
        return Fail(ErrorCode::InvalidArgument,
                    "NetRange needs a single number, and NetPrecision when it is a real number");
    }

    if (meta.precision != 0.0 && ((!scalar && !vector) || full || direction || scale ||
                                  !math::IsFinite(meta.precision) || meta.precision < 0.0)) {
        return Fail(ErrorCode::InvalidArgument,
                    "NetPrecision needs a real number or a vector, and a positive value");
    }

    if ((direction || scale) && !vector) {
        return Fail(ErrorCode::InvalidArgument, "NetQuantize = Direction and Scale need a vector");
    }

    const bool usesBits = direction || (node.form == NetValueForm::Rotation && !full);
    if (meta.componentBits != 0 && (!usesBits || meta.componentBits < NetMinComponentBits ||
                                    meta.componentBits > NetMaxComponentBits)) {
        return Fail(ErrorCode::InvalidArgument,
                    "NetBits needs a rotation or a direction, and 4 to 20 bits");
    }

    NetEncoding& observed = node.observed;
    if (meta.hasRange) {
        observed.kind = NetEncodingKind::Fixed;
        observed.range = NetFixedRange{meta.realMinimum, meta.realMaximum, meta.precision};
        constexpr double SingleLimit = static_cast<double>(NumericLimits<float>::Max());
        if (node.kind == ValueKind::Float32 &&
            (meta.realMinimum < -SingleLimit || meta.realMaximum > SingleLimit)) {
            return Fail(ErrorCode::InvalidArgument, "NetRange does not fit in a 32-bit number");
        }

        if (!observed.range.IsValid()) {
            return Fail(ErrorCode::InvalidArgument,
                        "NetRange is empty or has more than 2^32 steps");
        }
    } else if (meta.precision != 0.0) {
        observed.kind = NetEncodingKind::Step;
        observed.precision = meta.precision;
    } else if (direction) {
        observed.kind = NetEncodingKind::Direction;
        observed.bits = meta.componentBits != 0 ? meta.componentBits : NetDefaultDirectionBits;
    } else if (scale) {
        observed.kind = NetEncodingKind::Scale;
    } else if (node.form == NetValueForm::Rotation && !full) {
        observed.kind = NetEncodingKind::Smallest;
        observed.bits = meta.componentBits != 0 ? meta.componentBits : NetDefaultRotationBits;
    } else if (node.form == NetValueForm::Angles && !full) {
        observed.kind = NetEncodingKind::Short;
    }

    node.isRounded = true;
    node.unreduced = vector && observed.kind == NetEncodingKind::Full;
    node.stored = observed;
    if (predicted) {
        // 예측은 매 스텝 이 정밀도로 맞춘 값에서 이어 가므로 거칠면 느린 움직임이 사라진다(6.3절).
        switch (observed.kind) {
        case NetEncodingKind::Step:
            if (vector) {
                node.stored.precision = observed.precision < NetPredictedPrecision
                                            ? observed.precision
                                            : NetPredictedPrecision;
            } else {
                node.stored = NetEncoding{};
            }

            break;
        case NetEncodingKind::Direction:
        case NetEncodingKind::Smallest:
            node.stored.bits = NetPredictedRotationBits;
            break;
        case NetEncodingKind::Full:
        case NetEncodingKind::Fixed:
        case NetEncodingKind::Short:
            node.stored = NetEncoding{};
            break;
        case NetEncodingKind::Scale:
            break; // float면 예측에도 충분하다
        }
    }

    const uint64 storedBits = real_cell::MaxBits(node, node.stored);
    const uint64 observedBits = real_cell::MaxBits(node, node.observed);
    SetCell(node, real_cell::StateBytes(node, node.stored),
            real_cell::StateAlignment(node, node.stored),
            storedBits > observedBits ? storedBits : observedBits);
    return Result<void>::Success();
}

Result<void> NetSchemaBuilder::BuildStruct(uint32 index, const NetValueShape& shape,
                                           const FieldNetMeta& meta, bool predicted,
                                           uint32 depth) noexcept {
    // Transform의 지정자는 맞는 멤버에 나눠 준다. 크기는 언제나 그대로 보낸다.
    FieldNetMeta transform[TransformMemberCount] = {};
    const bool isTransform = shape.math == NetMathType::Transform;
    if (isTransform) {
        if (shape.children.Size() != TransformMemberCount || meta.hasRange ||
            meta.quantize == NetQuantizeMode::Direction ||
            meta.quantize == NetQuantizeMode::Scale) {
            return Fail(ErrorCode::InvalidArgument,
                        "a transform takes NetPrecision, NetBits and NetQuantize = Full");
        }

        transform[0].componentBits = meta.componentBits;
        transform[0].quantize = meta.quantize;
        transform[1].precision = meta.precision;
        transform[1].quantize = meta.quantize;
    } else if (HasValueSpecifier(meta)) {
        return Fail(ErrorCode::InvalidArgument,
                    "a struct takes its value specifiers from the members");
    }

    if (auto added = AddChildren(index, shape.children.Size()); !added) {
        return added;
    }

    const uint32 first = schema_.nodes_[index].firstChild;
    uint64 size = 0;
    uint64 maxBits = 0;
    uint32 alignment = 1;
    bool hasBlocks = false;
    bool hasObjects = false;
    bool isRounded = false;
    bool isPlain = true;
    for (usize child = 0; child < shape.children.Size(); ++child) {
        const NetValueShape& member = shape.children[child];
        failure_.member = member.name;
        const FieldNetMeta& memberMeta =
            isTransform ? transform[child] : (member.net != nullptr ? *member.net : DefaultMeta);
        if (member.address == nullptr || HasFieldSpecifier(memberMeta)) {
            return Fail(ErrorCode::InvalidArgument,
                        "a struct member needs an address and no field specifiers");
        }

        if (!HasReferenceWrite(member)) {
            return Fail(ErrorCode::Unsupported, MissingReferenceWrite);
        }

        const auto node = static_cast<uint32>(first + child);
        if (auto built = BuildNode(node, member, memberMeta, predicted, depth + 1); !built) {
            return built;
        }

        NetValueNode& built = schema_.nodes_[node];
        built.name = member.name;
        built.stateOffset = AlignUp(static_cast<uint32>(size), built.stateAlignment);
        size = uint64{built.stateOffset} + built.stateSize;
        maxBits += built.maxBits;
        alignment = built.stateAlignment > alignment ? built.stateAlignment : alignment;
        hasBlocks = hasBlocks || built.hasBlocks;
        hasObjects = hasObjects || built.hasObjects;
        isRounded = isRounded || built.isRounded;
        isPlain = isPlain && built.isPlain;
        if (size > NetMaxStateBytes) {
            return Fail(ErrorCode::CapacityExceeded, "the replicated state is larger than 64 KiB");
        }
    }

    NetValueNode& node = schema_.nodes_[index];
    SetCell(node, AlignUp(static_cast<uint32>(size), alignment), alignment, maxBits);
    node.entrySize = node.stateSize;
    node.hasBlocks = hasBlocks;
    node.isPlain = isPlain;
    node.hasObjects = hasObjects;
    node.isRounded = isRounded;
    return Result<void>::Success();
}

Result<void> NetSchemaBuilder::BuildContainer(uint32 index, const NetValueShape& shape,
                                              const FieldNetMeta& meta, bool predicted,
                                              uint32 depth) noexcept {
    const NetValueForm form = schema_.nodes_[index].form;
    const bool keyed = IsKeyedForm(form);
    // NetArray·NetList의 모양에는 원소만 있다. 키인 ID는 여기서 더한다.
    const bool elementId = keyed && shape.container->identity == RuntimeElementIdentity::ElementId;
    const usize partCount = form == NetValueForm::Map || form == NetValueForm::KeyedMap ? 2 : 1;
    const usize shapeCount = elementId ? 1 : partCount;
    if (shape.container == nullptr || shape.children.Size() != shapeCount ||
        (form == NetValueForm::FixedArray && shape.elementCount == 0)) {
        return Fail(ErrorCode::InvalidArgument,
                    "the container operations, element or element count is missing");
    }

    if (auto added = AddChildren(index, partCount); !added) {
        return added;
    }

    FieldNetMeta elementMeta = meta;
    elementMeta.condition = NetFieldCondition::None;
    elementMeta.group = {};
    elementMeta.predicted = false;
    elementMeta.split = false;
    elementMeta.delta = false;
    elementMeta.maxCount = 0;
    elementMeta.maxElementBytes = 0;

    const uint32 first = schema_.nodes_[index].firstChild;
    // Optional의 첫 byte는 값이 있는지다.
    uint64 size = form == NetValueForm::Optional ? 1 : 0;
    uint64 entryBits = 0;
    uint32 alignment = 1;
    bool hasBlocks = false;
    bool hasObjects = false;
    bool isRounded = false;
    bool isPlain = true;
    bool holdsText = false;
    for (usize child = 0; child < partCount; ++child) {
        // Map의 키는 문자열 상한만 받는다.
        const bool key = partCount == 2 && child == 0;
        const NetValueShape& childShape =
            elementId ? (key ? ElementIdShape : shape.children[0]) : shape.children[child];
        FieldNetMeta childMeta = key ? DefaultMeta : elementMeta;
        const NetValueForm childForm = FormOf(childShape);
        if (childForm == NetValueForm::String || childForm == NetValueForm::Text) {
            childMeta.maxCount = meta.maxElementBytes;
            holdsText = true;
        }

        const auto node = static_cast<uint32>(first + child);
        if (auto built = BuildNode(node, childShape, childMeta, predicted, depth + 1); !built) {
            return built;
        }

        NetValueNode& built = schema_.nodes_[node];
        built.assignReference = shape.container->assignElement;
        if (IsContainerForm(built.form)) {
            return Fail(ErrorCode::Unsupported, "a container cannot hold another container");
        }

        if (childShape.kind == ValueKind::ObjectReference &&
            (shape.container->replaceOwned == nullptr ||
             (form == NetValueForm::FixedArray && built.assignReference == nullptr))) {
            return Fail(ErrorCode::Unsupported, MissingReferenceWrite);
        }

        if ((key || form == NetValueForm::Set || form == NetValueForm::KeyedSet) &&
            !IsKeyForm(built.form)) {
            return Fail(ErrorCode::Unsupported, "this type cannot be a key");
        }

        built.stateOffset = AlignUp(static_cast<uint32>(size), built.stateAlignment);
        size = uint64{built.stateOffset} + built.stateSize;
        entryBits += built.maxBits;
        alignment = built.stateAlignment > alignment ? built.stateAlignment : alignment;
        hasBlocks = hasBlocks || built.hasBlocks;
        hasObjects = hasObjects || built.hasObjects;
        isRounded = isRounded || built.isRounded;
        isPlain = isPlain && built.isPlain;
    }

    if (meta.maxElementBytes != 0 && !holdsText) {
        return Fail(ErrorCode::InvalidArgument, "NetMaxElementBytes needs a container of strings");
    }

    NetValueNode& node = schema_.nodes_[index];
    node.entrySize = AlignUp(static_cast<uint32>(size), alignment);
    node.hasObjects = hasObjects;
    node.isRounded = isRounded;
    if (form == NetValueForm::Optional) {
        node.hasBlocks = hasBlocks;
        node.isPlain = isPlain;
        SetCell(node, node.entrySize, alignment, 1 + entryBits);
        return Result<void>::Success();
    }

    if (form == NetValueForm::FixedArray) {
        node.maxCount = shape.elementCount;
        node.hasBlocks = hasBlocks;
        node.isPlain = isPlain;
        const uint64 total = uint64{node.entrySize} * node.maxCount;
        if (total > NetMaxStateBytes) {
            return Fail(ErrorCode::CapacityExceeded, "the replicated state is larger than 64 KiB");
        }

        SetCell(node, static_cast<uint32>(total), alignment, entryBits * node.maxCount);
    } else {
        if (shape.maxElements != 0 && meta.maxCount > shape.maxElements) {
            return Fail(ErrorCode::InvalidArgument, "NetMaxCount is larger than MaxElements");
        }

        const uint32 standard = keyed ? NetDefaultKeyedCount : NetDefaultElementCount;
        const uint32 fallback =
            shape.maxElements != 0 && shape.maxElements < standard ? shape.maxElements : standard;
        node.maxCount = meta.maxCount != 0 ? meta.maxCount : fallback;
        node.hasBlocks = true;
        const uint64 fullBits = NetBitsForRange(node.maxCount) + entryBits * node.maxCount;
        if (keyed) {
            // delta는 바뀐 원소와 지운 키를 더해 전체 원소 수보다 적을 때만 쓰므로, 전체보다 많이
            // 쓰는 것은 지운 키의 수뿐이다.
            SetCell<NetKeyedCell>(node,
                                  1 + fullBits + NetBitsForRange(NetTombstoneLimit(node.maxCount)));
            if (entryBits > NetMaxKeyedEntryBits) {
                return Fail(ErrorCode::CapacityExceeded,
                            "an element can need more than 16384 bits; lower NetMaxElementBytes or "
                            "reduce the element");
            }

            return node.maxBits <= NetMaxKeyedBits
                       ? Result<void>::Success()
                       : Fail(ErrorCode::CapacityExceeded,
                              "the container can need more than 2097152 bits; lower NetMaxCount or "
                              "NetMaxElementBytes, or reduce the element");
        }

        SetCell<NetStateBlock*>(node, fullBits);
    }

    return CheckContainer(node.maxBits, holdsText);
}

} // namespace rocks::net
