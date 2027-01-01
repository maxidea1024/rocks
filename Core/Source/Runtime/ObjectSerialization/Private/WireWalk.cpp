#include "WireWalk.h"

#include <Object/PropertyBagTypes.h>
#include <Serialization/PropertyBagWire.h>
#include <Serialization/TextWire.h>

namespace rocks::wire_walk {

ErrorCode WalkError(ErrorCode code) noexcept {
    return code == ErrorCode::InvalidArgument || code == ErrorCode::Unsupported
               ? ErrorCode::CorruptData
               : code;
}

ArchiveLimits WalkLimits(usize bytes) noexcept {
    ArchiveLimits limits;
    limits.maxTotalBytes = bytes;
    limits.maxValueBytes = bytes;
    limits.maxOperations = NumericLimits<uint64>::Max();
    limits.maxWork = NumericLimits<uint64>::Max();
    return limits;
}

Result<RecordReader> OpenWalk(Allocator& allocator, Span<const uint8> record) noexcept {
    auto header = ReadRecordHeader(record);
    if (!header) {
        return Result<RecordReader>::Failure(header.Error());
    }

    return RecordReader::Open(allocator, record, header.Value().schema,
                              header.Value().schemaVersion, header.Value().schemaVersion,
                              {WalkLimits(record.Size()), WalkMaxFields});
}

Result<PackedRecordsReader> OpenPackedWalk(Allocator& allocator,
                                           Span<const uint8> payload) noexcept {
    auto created = ArchiveReader::Create(payload, WalkLimits(payload.Size()));
    if (!created) {
        return Result<PackedRecordsReader>::Failure(created.Error());
    }

    // 원소 수는 값 byte가 정한다.
    auto opened =
        PackedRecordsReader::Open(allocator, Move(created.Value()), NumericLimits<uint32>::Max());
    return opened ? Move(opened) : Result<PackedRecordsReader>::Failure(WalkError(opened.Error()));
}

Result<Span<const uint8>> PropertyBagRecordOf(Span<const uint8> content) noexcept {
    using Out = Result<Span<const uint8>>;
    auto created = ArchiveReader::Create(content, WalkLimits(content.Size()));
    if (!created) {
        return Out::Failure(created.Error());
    }

    auto wire = ReadPropertyBagField(created.Value(), static_cast<uint32>(MaxPropertyBagProperties),
                                     nullptr);
    if (!wire) {
        return Out::Failure(wire.Error() == ErrorCode::InvalidArgument ? ErrorCode::CorruptData
                                                                       : wire.Error());
    }

    if (wire.Value().version != PropertyBagFormatVersion) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    return Out::Success(wire.Value().record);
}

Result<Span<const uint8>> SliceSlotValue(ArchiveReader& reader, Span<const uint8> source,
                                         uint32 wire) noexcept {
    using Out = Result<Span<const uint8>>;
    const usize start = reader.Position();
    Result<void> read = Result<void>::Success();
    switch (static_cast<WireType>(wire)) {
    case WireType::Bool: {
        auto value = reader.ReadBool();
        read = value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        break;
    }
    case WireType::U32:
    case WireType::F32: {
        auto value = reader.ReadRaw(4);
        read = value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        break;
    }
    case WireType::U64:
    case WireType::I64:
    case WireType::F64: {
        auto value = reader.ReadRaw(8);
        read = value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        break;
    }
    case WireType::Guid: {
        auto value = reader.ReadRaw(16);
        read = value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        break;
    }
    case WireType::String:
    case WireType::Bytes: {
        auto value = reader.ReadBytes();
        read = value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        break;
    }
    case WireType::SoftObjectReference: {
        auto asset = reader.ReadRaw(16);
        if (!asset) {
            return Out::Failure(asset.Error());
        }

        auto path = reader.ReadBytes();
        read = path ? Result<void>::Success() : Result<void>::Failure(path.Error());
        break;
    }
    case WireType::Text: {
        auto value = ReadTextWire(reader);
        read = value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        break;
    }
    case WireType::Record:
    case WireType::InstancedStruct:
    case WireType::PropertyBag: {
        auto length = reader.ReadU64();
        if (!length) {
            return Out::Failure(length.Error());
        }

        if (length.Value() > reader.Remaining()) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        const usize content = reader.Position();
        auto skipped = reader.ReadRaw(static_cast<usize>(length.Value()));
        if (!skipped) {
            return Out::Failure(skipped.Error());
        }

        return Out::Success(
            Span<const uint8>(source.Data() + content, static_cast<usize>(length.Value())));
    }
    default:
        return Out::Failure(ErrorCode::Unsupported);
    }

    if (!read) {
        return Out::Failure(read.Error() == ErrorCode::InvalidArgument ? ErrorCode::CorruptData
                                                                       : read.Error());
    }

    return Out::Success(Span<const uint8>(source.Data() + start, reader.Position() - start));
}

} // namespace rocks::wire_walk
