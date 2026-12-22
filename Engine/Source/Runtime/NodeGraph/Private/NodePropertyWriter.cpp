#include <NodeGraph/NodePropertyWriter.h>

#include <Base/NumericLimits.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <Serialization/RecordList.h>

// 값 struct Record 쓰기다(Docs/Design/NodeGraph 11.4.7절 NG5e2).
namespace rocks::nodegraph {

namespace {

// 부호 없는 정수 필드 종류인지다.
bool PropertyWriterUnsignedKind(ValueKind kind) noexcept {
    return kind == ValueKind::UInt8 || kind == ValueKind::UInt16 || kind == ValueKind::UInt32 ||
           kind == ValueKind::UInt64;
}

// 부호 있는 정수 필드 종류인지다(enum은 받지 않는다 — 머리말).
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

    if (schema_->fields[index.Value()].value.kind != ValueKind::Guid) {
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

Result<void> NodePropertyWriter::WriteStructArray(StringView field, const TypeSchema& element,
                                                  Span<const Span<const uint8>> elements) noexcept {
    auto index = Prepare(field);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const FieldSchema& schema = schema_->fields[index.Value()];
    if (schema.value.kind != ValueKind::Array || schema.element.kind != ValueKind::Struct ||
        schema.element.type != element.id) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (elements.Size() > schema.maxElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    ArchiveWriter payload(*allocator_);
    auto list = RecordListWriter::Begin(payload, static_cast<uint32>(elements.Size()));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (const Span<const uint8> record : elements) {
        auto header = ReadRecordHeader(record);
        if (!header) {
            return Result<void>::Failure(header.Error());
        }

        if (header.Value().schema != element.id ||
            header.Value().schemaVersion != element.version) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto begun = list.Value().BeginItem(); !begun) {
            return begun;
        }

        if (auto written = payload.WriteRaw(record); !written) {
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
