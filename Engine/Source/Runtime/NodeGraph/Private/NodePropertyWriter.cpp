#include <NodeGraph/NodePropertyWriter.h>

#include <Base/NumericLimits.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <Serialization/RecordList.h>
#include <Serialization/ValueArray.h>

// 값 struct Record 쓰기다(Docs/Design/NodeGraph 11.4.7절 NG5e2).
namespace rocks::nodegraph {

namespace {

// 부호 없는 정수 필드 종류인지다.
bool PropertyWriterUnsignedKind(ValueKind kind) noexcept {
    return kind == ValueKind::UInt8 || kind == ValueKind::UInt16 || kind == ValueKind::UInt32 ||
           kind == ValueKind::UInt64;
}

// 부호 있는 정수 필드 종류인지다(enum은 WriteEnum이 받는다).
bool PropertyWriterSignedKind(ValueKind kind) noexcept {
    return kind == ValueKind::Int8 || kind == ValueKind::Int16 || kind == ValueKind::Int32 ||
           kind == ValueKind::Int64;
}

// 좁은 부호 없는 정수 종류(UInt8·UInt16·UInt32)의 상한이다. 리플렉션 load가 Overflow로 보는 폭과
// 같다(ObjectRuntime FieldValueWire — NodeGraph 손 소스는 Object 헤더를 쓰지 않는다, 11.1절).
uint64 PropertyWriterUnsignedLimit(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::UInt8:
        return NumericLimits<uint8>::Max();
    case ValueKind::UInt16:
        return NumericLimits<uint16>::Max();
    case ValueKind::UInt32:
        return NumericLimits<uint32>::Max();
    default:
        return NumericLimits<uint64>::Max();
    }
}

// value가 부호 있는 정수 종류 kind의 폭 안인지다(Int64는 늘 참 — load와 같은 판정).
bool PropertyWriterFitsSigned(ValueKind kind, int64 value) noexcept {
    switch (kind) {
    case ValueKind::Int8:
        return value >= NumericLimits<int8>::Min() && value <= NumericLimits<int8>::Max();
    case ValueKind::Int16:
        return value >= NumericLimits<int16>::Min() && value <= NumericLimits<int16>::Max();
    case ValueKind::Int32:
        return value >= NumericLimits<int32>::Min() && value <= NumericLimits<int32>::Max();
    default:
        return true;
    }
}

// 두 필드의 값을 wire 그대로 옮길 수 있는지다.
bool PropertyWriterSameType(const FieldSchema& from, const FieldSchema& to) noexcept {
    const auto same = [](const ValueType& left, const ValueType& right) noexcept {
        return left.kind == right.kind && left.type == right.type;
    };
    return from.value.kind != ValueKind::Opaque && same(from.value, to.value) &&
           same(from.element, to.element) && same(from.key, to.key) &&
           from.maxElements <= to.maxElements;
}

bool PropertyWriterHasName(Span<const StringView> names, StringView name) noexcept {
    for (const StringView candidate : names) {
        if (candidate == name) {
            return true;
        }
    }

    return false;
}

} // namespace

NodePropertyWriter::NodePropertyWriter(Allocator& allocator, const TypeSchema& schema) noexcept
    : allocator_(&allocator), schema_(&schema), fields_(allocator), bytes_(allocator) {
}

Result<usize> NodePropertyWriter::Prepare(StringView field) const noexcept {
    for (usize index = 0; index < schema_->fields.Size(); ++index) {
        const FieldSchema& entry = schema_->fields[index];
        if (StringView(entry.name.Data(), entry.name.Size()) != field) {
            continue;
        }

        for (const Field& written : fields_) {
            if (written.index == index) {
                return Result<usize>::Failure(ErrorCode::AlreadyExists);
            }
        }

        return Result<usize>::Success(index);
    }

    return Result<usize>::Failure(ErrorCode::NotFound);
}

Result<void> NodePropertyWriter::Store(usize index, uint32 wire,
                                       Span<const uint8> payload) noexcept {
    Field field;
    field.index = index;
    field.wire = wire;
    field.offset = bytes_.Size();
    field.size = payload.Size();
    if (auto reserved = fields_.TryReserve(fields_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto appended = bytes_.TryAppend(payload); !appended) {
        return appended;
    }

    return fields_.TryPushBack(field);
}

Result<void> NodePropertyWriter::WriteBool(StringView field, bool value) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    if (schema_->fields[index.Value()].value.kind != ValueKind::Bool) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    ArchiveWriter payload(*allocator_);
    if (auto written = payload.WriteBool(value); !written) {
        return written;
    }

    return Store(index.Value(), static_cast<uint32>(WireType::Bool), payload.View());
}

Result<void> NodePropertyWriter::WriteInteger(StringView field, int64 value) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const ValueKind kind = schema_->fields[index.Value()].value.kind;
    ArchiveWriter payload(*allocator_);
    if (PropertyWriterUnsignedKind(kind)) {
        if (value < 0) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        const uint64 unsignedValue = static_cast<uint64>(value);
        if (kind == ValueKind::UInt64) {
            if (auto written = payload.WriteU64(unsignedValue); !written) {
                return written;
            }

            return Store(index.Value(), static_cast<uint32>(WireType::U64), payload.View());
        }

        if (unsignedValue > PropertyWriterUnsignedLimit(kind)) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        if (auto written = payload.WriteU32(static_cast<uint32>(unsignedValue)); !written) {
            return written;
        }

        return Store(index.Value(), static_cast<uint32>(WireType::U32), payload.View());
    }

    if (!PropertyWriterSignedKind(kind)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (!PropertyWriterFitsSigned(kind, value)) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    if (auto written = payload.WriteI64(value); !written) {
        return written;
    }

    return Store(index.Value(), static_cast<uint32>(WireType::I64), payload.View());
}

Result<void> NodePropertyWriter::WriteFloat(StringView field, float value) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    if (schema_->fields[index.Value()].value.kind != ValueKind::Float32) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    ArchiveWriter payload(*allocator_);
    if (auto written = payload.WriteF32(value); !written) {
        return written;
    }

    return Store(index.Value(), static_cast<uint32>(WireType::F32), payload.View());
}

Result<void> NodePropertyWriter::WriteDouble(StringView field, double value) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    if (schema_->fields[index.Value()].value.kind != ValueKind::Float64) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    ArchiveWriter payload(*allocator_);
    if (auto written = payload.WriteF64(value); !written) {
        return written;
    }

    return Store(index.Value(), static_cast<uint32>(WireType::F64), payload.View());
}

Result<void> NodePropertyWriter::WriteGuid(StringView field, Guid value) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const ValueKind kind = schema_->fields[index.Value()].value.kind;
    if (kind != ValueKind::Guid && kind != ValueKind::AssetId) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    ArchiveWriter payload(*allocator_);
    if (auto written = payload.WriteGuid(value); !written) {
        return written;
    }

    return Store(index.Value(), static_cast<uint32>(WireType::Guid), payload.View());
}

Result<void> NodePropertyWriter::WriteText(StringView field, StringView value) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const ValueKind kind = schema_->fields[index.Value()].value.kind;
    if (kind != ValueKind::Utf8String && kind != ValueKind::Name) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    ArchiveWriter payload(*allocator_);
    if (auto written = payload.WriteString(value); !written) {
        return written;
    }

    return Store(index.Value(), static_cast<uint32>(WireType::String), payload.View());
}

Result<void> NodePropertyWriter::WriteEnumValue(StringView field, TypeId type,
                                                int64 value) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const ValueType& target = schema_->fields[index.Value()].value;
    if (target.kind != ValueKind::Enum || target.type != type) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    ArchiveWriter payload(*allocator_);
    if (auto written = payload.WriteI64(value); !written) {
        return written;
    }

    return Store(index.Value(), static_cast<uint32>(WireType::I64), payload.View());
}

Result<void> NodePropertyWriter::WriteTextArray(StringView field,
                                                Span<const StringView> values) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const FieldSchema& target = schema_->fields[index.Value()];
    if (target.value.kind != ValueKind::Array ||
        (target.element.kind != ValueKind::Utf8String && target.element.kind != ValueKind::Name)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (values.Size() > target.maxElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    ArchiveWriter payload(*allocator_);
    auto array =
        ValueArrayWriter::Begin(payload, WireType::String, static_cast<uint32>(values.Size()),
                                ArchiveLimits{}.maxValueBytes, target.maxElements);
    if (!array) {
        return Result<void>::Failure(array.Error());
    }

    for (StringView value : values) {
        if (auto written = payload.WriteString(value); !written) {
            return written;
        }
    }

    if (auto ended = array.Value().End(); !ended) {
        return ended;
    }

    return Store(index.Value(), static_cast<uint32>(WireType::ValueArray), payload.View());
}

Result<void> NodePropertyWriter::WriteGuidArray(StringView field,
                                                Span<const Guid> values) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const FieldSchema& target = schema_->fields[index.Value()];
    if (target.value.kind != ValueKind::Array ||
        (target.element.kind != ValueKind::Guid && target.element.kind != ValueKind::AssetId)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (values.Size() > target.maxElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    ArchiveWriter payload(*allocator_);
    auto array =
        ValueArrayWriter::Begin(payload, WireType::Guid, static_cast<uint32>(values.Size()),
                                ArchiveLimits{}.maxValueBytes, target.maxElements);
    if (!array) {
        return Result<void>::Failure(array.Error());
    }

    for (const Guid& value : values) {
        if (auto written = payload.WriteGuid(value); !written) {
            return written;
        }
    }

    if (auto ended = array.Value().End(); !ended) {
        return ended;
    }

    return Store(index.Value(), static_cast<uint32>(WireType::ValueArray), payload.View());
}

Result<void> NodePropertyWriter::WriteDoubleArray(StringView field,
                                                  Span<const double> values) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const FieldSchema& target = schema_->fields[index.Value()];
    if (target.value.kind != ValueKind::Array || target.element.kind != ValueKind::Float64) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (values.Size() > target.maxElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    ArchiveWriter payload(*allocator_);
    auto array = ValueArrayWriter::Begin(payload, WireType::F64, static_cast<uint32>(values.Size()),
                                         ArchiveLimits{}.maxValueBytes, target.maxElements);
    if (!array) {
        return Result<void>::Failure(array.Error());
    }

    for (double value : values) {
        if (auto written = payload.WriteF64(value); !written) {
            return written;
        }
    }

    if (auto ended = array.Value().End(); !ended) {
        return ended;
    }

    return Store(index.Value(), static_cast<uint32>(WireType::ValueArray), payload.View());
}

Result<void> NodePropertyWriter::WriteRecordArray(StringView field, const TypeSchema& element,
                                                  Span<const Array<uint8>> items) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const FieldSchema& target = schema_->fields[index.Value()];
    if (target.value.kind != ValueKind::Array || target.element.kind != ValueKind::Struct ||
        target.element.type != element.id) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (items.Size() > target.maxElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    ArchiveWriter payload(*allocator_);
    auto list = RecordListWriter::Begin(payload, static_cast<uint32>(items.Size()));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (const Array<uint8>& item : items) {
        auto header = ReadRecordHeader(item.View());
        if (!header || header.Value().schema != element.id ||
            header.Value().schemaVersion != element.version) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto begun = list.Value().BeginItem(); !begun) {
            return begun;
        }

        if (auto written = payload.WriteRaw(item.View()); !written) {
            return written;
        }

        if (auto ended = list.Value().EndItem(); !ended) {
            return ended;
        }
    }

    if (auto ended = list.Value().End(); !ended) {
        return ended;
    }

    return Store(index.Value(), static_cast<uint32>(WireType::RecordList), payload.View());
}

Result<void> NodePropertyWriter::WriteRecord(StringView field, const TypeSchema& element,
                                             Span<const uint8> record) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const ValueType& target = schema_->fields[index.Value()].value;
    if (target.kind != ValueKind::Struct || target.type != element.id) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto header = ReadRecordHeader(record);
    if (!header || header.Value().schema != element.id ||
        header.Value().schemaVersion != element.version) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Store(index.Value(), static_cast<uint32>(WireType::Record), record);
}

Result<void> NodePropertyWriter::CopyFieldsExcept(NodePropertyReader& source,
                                                  Span<const StringView> except) noexcept {
    // 뺄 필드는 새 값을 이미 썼을 수 있다. 이름만 본다.
    for (const StringView name : except) {
        if (auto known = Prepare(name); !known && known.Error() != ErrorCode::AlreadyExists) {
            return Result<void>::Failure(known.Error());
        }
    }

    for (const FieldSchema& field : schema_->fields) {
        const StringView name(field.name.Data(), field.name.Size());
        bool skipped = false;
        for (const StringView excluded : except) {
            skipped = skipped || excluded == name;
        }

        if (skipped) {
            continue;
        }

        if (auto copied = CopyField(name, source); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

Result<void> NodePropertyWriter::CopyField(StringView field, NodePropertyReader& source) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    if (source.Schema().id != schema_->id) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (source.StoredVersion() != schema_->version) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto found = source.Find(field);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (!found.Value()) {
        return Result<void>::Success();
    }

    return Store(index.Value(), found.Value()->wireType, found.Value()->payload);
}

Result<void> NodePropertyWriter::CopyMatchingFields(NodePropertyReader& source,
                                                    Span<const StringView> except) noexcept {
    if (source.StoredVersion() != source.Schema().version) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (const FieldSchema& from : source.Schema().fields) {
        const StringView name(from.name.Data(), from.name.Size());
        const auto index = Prepare(name);
        // 이 종류에 없거나 이미 쓴 필드다.
        if (!index || PropertyWriterHasName(except, name) ||
            !PropertyWriterSameType(from, schema_->fields[index.Value()])) {
            continue;
        }

        auto found = source.Find(name);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (!found.Value()) {
            continue;
        }

        if (auto stored = Store(index.Value(), found.Value()->wireType, found.Value()->payload);
            !stored) {
            return stored;
        }
    }

    return Result<void>::Success();
}

Result<Array<uint8>> NodePropertyWriter::Finish() const noexcept {
    RecordBuilder builder(*allocator_, schema_->id, schema_->version);
    for (usize index = 0; index < schema_->fields.Size(); ++index) {
        for (const Field& field : fields_) {
            if (field.index != index) {
                continue;
            }

            const Span<const uint8> payload(bytes_.View().Data() + field.offset, field.size);
            if (auto added = builder.AddField(schema_->fields[index].id, field.wire, payload);
                !added) {
                return Result<Array<uint8>>::Failure(added.Error());
            }
        }
    }

    return builder.Build();
}

} // namespace rocks::nodegraph
