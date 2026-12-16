#include <Serialization/PropertyBagWire.h>
#include <Base/Endian.h>
#include <Serialization/Record.h>

#include "WireInternal.h"

namespace rocks {
namespace {

using detail::LengthPrefixBytes;

// 서술 하나의 최소 byte 수다(Guid 16 + 이름 길이 8 + 값 종류 1 + Guid 16 + 컨테이너 1 + 키 종류 1 +
// Guid 16 — 이름 0 byte).
constexpr usize MinDescBytes = 16 + LengthPrefixBytes + 1 + 16 + 1 + 1 + 16;

// 서술 하나를 in에서 읽는다(실패한 칸의 오류 — cursor 복원은 호출자).
Result<PropertyBagWireDesc> ReadDesc(ArchiveReader& in) noexcept {
    PropertyBagWireDesc desc;
    auto id = in.ReadGuid();
    if (!id) {
        return Result<PropertyBagWireDesc>::Failure(id.Error());
    }

    auto name = in.ReadStringView();
    if (!name) {
        return Result<PropertyBagWireDesc>::Failure(name.Error());
    }

    auto valueType = in.ReadU8();
    if (!valueType) {
        return Result<PropertyBagWireDesc>::Failure(valueType.Error());
    }

    auto valueTypeId = in.ReadGuid();
    if (!valueTypeId) {
        return Result<PropertyBagWireDesc>::Failure(valueTypeId.Error());
    }

    auto container = in.ReadU8();
    if (!container) {
        return Result<PropertyBagWireDesc>::Failure(container.Error());
    }

    auto keyType = in.ReadU8();
    if (!keyType) {
        return Result<PropertyBagWireDesc>::Failure(keyType.Error());
    }

    auto keyTypeId = in.ReadGuid();
    if (!keyTypeId) {
        return Result<PropertyBagWireDesc>::Failure(keyTypeId.Error());
    }

    desc.id = id.Value();
    desc.name = name.Value();
    desc.valueType = valueType.Value();
    desc.valueTypeId = valueTypeId.Value();
    desc.container = container.Value();
    desc.keyType = keyType.Value();
    desc.keyTypeId = keyTypeId.Value();
    return Result<PropertyBagWireDesc>::Success(desc);
}

// in의 지금 위치부터 end(절대 위치)까지를 묶음 하나로 읽는다(실패 처리 — 되돌리기는 호출자).
Result<PropertyBagWire> ReadContent(ArchiveReader& in, usize end, uint32 maxDescs,
                                    Array<PropertyBagWireDesc>* descs) noexcept {
    PropertyBagWire wire;
    auto version = in.ReadU8();
    if (!version) {
        return Result<PropertyBagWire>::Failure(version.Error());
    }

    auto count = in.ReadU32();
    if (!count) {
        return Result<PropertyBagWire>::Failure(count.Error());
    }

    if (in.Position() > end) {
        return Result<PropertyBagWire>::Failure(ErrorCode::CorruptData);
    }

    wire.version = version.Value();
    wire.descCount = count.Value();
    if (wire.descCount > maxDescs) {
        return Result<PropertyBagWire>::Failure(ErrorCode::CapacityExceeded);
    }

    // 서술 수에 비해 남은 byte가 모자라면 할당 전에 거부한다.
    if (static_cast<uint64>(wire.descCount) * MinDescBytes > end - in.Position()) {
        return Result<PropertyBagWire>::Failure(ErrorCode::CorruptData);
    }

    if (descs) {
        if (auto reserved = descs->TryReserve(descs->Size() + wire.descCount); !reserved) {
            return Result<PropertyBagWire>::Failure(reserved.Error());
        }
    }

    for (uint32 index = 0; index < wire.descCount; ++index) {
        auto desc = ReadDesc(in);
        if (!desc) {
            return Result<PropertyBagWire>::Failure(desc.Error());
        }

        if (in.Position() > end) {
            return Result<PropertyBagWire>::Failure(ErrorCode::CorruptData);
        }

        if (descs) {
            if (auto pushed = descs->TryPushBack(desc.Value()); !pushed) {
                return Result<PropertyBagWire>::Failure(pushed.Error());
            }
        }
    }

    const usize rest = end - in.Position();
    if (wire.descCount == 0) {
        if (rest != 0) {
            return Result<PropertyBagWire>::Failure(ErrorCode::CorruptData);
        }

        return Result<PropertyBagWire>::Success(wire);
    }

    auto record = detail::WireAccess::SkipContent(in, rest);
    if (!record) {
        return Result<PropertyBagWire>::Failure(record.Error());
    }

    auto header = ReadRecordHeader(record.Value());
    if (!header) {
        return Result<PropertyBagWire>::Failure(header.Error());
    }

    wire.record = record.Value();
    wire.schema = header.Value().schema;
    wire.schemaVersion = header.Value().schemaVersion;
    return Result<PropertyBagWire>::Success(wire);
}

// ReadContent를 부르고 실패하면 cursor와 descs를 되돌린다.
Result<PropertyBagWire> ReadRestoring(ArchiveReader& in, usize start, usize end, uint32 maxDescs,
                                      Array<PropertyBagWireDesc>* descs) noexcept {
    const usize before = descs ? descs->Size() : 0;
    auto wire = ReadContent(in, end, maxDescs, descs);
    if (!wire) {
        detail::WireAccess::Rewind(in, start);
        if (descs && descs->Size() > before) {
            static_cast<void>(descs->TryRemoveAt(before, descs->Size() - before));
        }
    }

    return wire;
}

} // namespace

Result<PropertyBagWire> ReadPropertyBagField(ArchiveReader& payload, uint32 maxDescs,
                                             Array<PropertyBagWireDesc>* descs) noexcept {
    const usize start = payload.Position();
    return ReadRestoring(payload, start, start + payload.Remaining(), maxDescs, descs);
}

Result<PropertyBagWire> ReadPropertyBagElement(ArchiveReader& elements, uint32 maxDescs,
                                               Array<PropertyBagWireDesc>* descs) noexcept {
    const usize start = elements.Position();
    auto length = elements.ReadU64();
    if (!length) {
        return Result<PropertyBagWire>::Failure(length.Error());
    }

    if (length.Value() > detail::WireAccess::MaxValueBytes(elements)) {
        detail::WireAccess::Rewind(elements, start);
        return Result<PropertyBagWire>::Failure(ErrorCode::CapacityExceeded);
    }

    if (length.Value() > elements.Remaining()) {
        detail::WireAccess::Rewind(elements, start);
        return Result<PropertyBagWire>::Failure(ErrorCode::CorruptData);
    }

    const usize end = elements.Position() + static_cast<usize>(length.Value());
    return ReadRestoring(elements, start, end, maxDescs, descs);
}

Result<PropertyBagWireWriter> PropertyBagWireWriter::Begin(ArchiveWriter& out, bool prefixed,
                                                           uint8 version,
                                                           uint32 descCount) noexcept {
    const usize start = out.ByteCount();
    if (prefixed) {
        if (auto written = out.WriteU64(0); !written) {
            return Result<PropertyBagWireWriter>::Failure(written.Error());
        }
    }

    if (auto written = out.WriteU8(version); !written) {
        return Result<PropertyBagWireWriter>::Failure(written.Error());
    }

    if (auto written = out.WriteU32(descCount); !written) {
        return Result<PropertyBagWireWriter>::Failure(written.Error());
    }

    PropertyBagWireWriter writer(out, start, prefixed, descCount);
    writer.descsEnd_ = out.ByteCount();
    return Result<PropertyBagWireWriter>::Success(Move(writer));
}

Result<void> PropertyBagWireWriter::AddDesc(const PropertyBagWireDesc& desc) noexcept {
    if (ended_ || written_ >= descCount_ || out_->ByteCount() != descsEnd_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto written = out_->WriteGuid(desc.id); !written) {
        return written;
    }

    if (auto written = out_->WriteString(desc.name); !written) {
        return written;
    }

    if (auto written = out_->WriteU8(desc.valueType); !written) {
        return written;
    }

    if (auto written = out_->WriteGuid(desc.valueTypeId); !written) {
        return written;
    }

    if (auto written = out_->WriteU8(desc.container); !written) {
        return written;
    }

    if (auto written = out_->WriteU8(desc.keyType); !written) {
        return written;
    }

    if (auto written = out_->WriteGuid(desc.keyTypeId); !written) {
        return written;
    }

    ++written_;
    descsEnd_ = out_->ByteCount();
    return Result<void>::Success();
}

Result<void> PropertyBagWireWriter::End() noexcept {
    // 이미 끝냈거나, 서술 수가 다르거나, out이 서술 끝보다 짧아졌으면(호출자가 out을 바꿨다) 버퍼를
    // 읽지 않는다.
    if (ended_ || written_ != descCount_ || out_->ByteCount() < descsEnd_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize recordBytes = out_->ByteCount() - descsEnd_;
    if (descCount_ == 0) {
        if (recordBytes != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    } else {
        const Span<const uint8> record(out_->View().Data() + descsEnd_, recordBytes);
        if (!ReadRecordHeader(record)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (prefixed_) {
        const usize contentBytes = out_->ByteCount() - start_ - LengthPrefixBytes;
        uint8 length[LengthPrefixBytes];
        StoreLittleEndian<uint64>(length, static_cast<uint64>(contentBytes));
        if (auto patched = detail::WireAccess::Patch(*out_, start_, length); !patched) {
            return patched;
        }
    }

    ended_ = true;
    return Result<void>::Success();
}

} // namespace rocks
