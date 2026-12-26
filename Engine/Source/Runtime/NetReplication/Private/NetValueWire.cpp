#include "NetRealCell.h"
#include "NetScalarCell.h"
#include "NetTextCell.h"
#include "NetValueOps.h"

#include <Platform/Fatal.h>

namespace rocks::net {

using scalar_cell::Load;
using scalar_cell::Store;

namespace {

const NetEncoding& WireEncoding(const NetValueNode& node, NetAudience audience) noexcept {
    return audience == NetAudience::Controller ? node.stored : node.observed;
}

// 8 bit 정수는 가변 길이로 줄지 않는다.
constexpr uint32 PlainIntegerBits = NetBitsPerByte;

void WriteInteger(const NetValueNode& node, const uint8* cell, NetBitWriter& writer) noexcept {
    const uint64 value = scalar_cell::LoadInteger(node.kind, cell);
    if (node.stateSize == 1) {
        writer.WriteBits(value, PlainIntegerBits);
    } else if (scalar_cell::IsSignedInteger(node.kind)) {
        writer.WriteVarInt(static_cast<int64>(value));
    } else {
        writer.WriteVarUInt(value);
    }
}

void ReadInteger(const NetValueNode& node, NetBitReader& reader, uint8* cell) noexcept {
    if (node.stateSize == 1) {
        Store(cell, static_cast<uint8>(reader.ReadBits(PlainIntegerBits)));
        return;
    }

    const uint64 value = scalar_cell::IsSignedInteger(node.kind)
                             ? static_cast<uint64>(reader.ReadVarInt())
                             : reader.ReadVarUInt();
    scalar_cell::StoreUnsigned(node.stateSize, cell, value);
    // 타입 폭을 넘는 값은 되읽으면 달라진다.
    if (scalar_cell::LoadInteger(node.kind, cell) != value) {
        reader.MarkFailed();
    }
}

// 읽은 값을 칸에 두거나 오류를 넘긴다.
template <class T, class Sink>
Result<void> Keep(Result<T> value, Sink&& store) noexcept {
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    store(value.Value());
    return Result<void>::Success();
}

void WriteGuid(NetBitWriter& writer, const Guid& id) noexcept {
    writer.WriteBits(id.high, NetMaxFieldBits);
    writer.WriteBits(id.low, NetMaxFieldBits);
}

} // namespace

void NetValueOps::Write(const NetValueNode& node, const uint8* cell, NetBitWriter& writer,
                        NetAudience audience) noexcept {
    const auto writeEntries = [&](const uint8* entries, usize count) noexcept {
        for (usize index = 0; index < count; ++index) {
            for (uint32 child = 0; child < node.childCount; ++child) {
                const NetValueNode& part = Child(node, child);
                Write(part, entries + index * node.entrySize + part.stateOffset, writer, audience);
            }
        }
    };

    switch (node.form) {
    case NetValueForm::None:
        return;
    case NetValueForm::Bool:
        writer.WriteBool(Load<uint8>(cell) != 0);
        return;
    case NetValueForm::Integer:
        WriteInteger(node, cell, writer);
        return;
    case NetValueForm::RangedInteger:
    case NetValueForm::Enumeration:
        writer.WriteBounded(scalar_cell::LoadUnsigned(node.stateSize, cell), node.span);
        return;
    case NetValueForm::Real:
    case NetValueForm::Vector:
    case NetValueForm::Rotation:
    case NetValueForm::Angles:
        real_cell::Write(node, WireEncoding(node, audience), cell, writer);
        return;
    case NetValueForm::Guid:
        WriteGuid(writer, Load<Guid>(cell));
        return;
    case NetValueForm::Name:
        References().WriteName(writer, Load<rocks::Name>(cell));
        return;
    case NetValueForm::Object:
        References().WriteObject(writer, Load<NetObjectReference>(cell));
        return;
    case NetValueForm::Asset:
        References().WriteAsset(writer, Load<AssetId>(cell));
        return;
    case NetValueForm::Class:
        References().WriteClass(writer, Load<TypeId>(cell));
        return;
    case NetValueForm::String:
    case NetValueForm::Text:
        WriteBytes(node, cell, writer);
        return;
    case NetValueForm::SoftObject: {
        const auto asset = Load<AssetId>(cell + offsetof(NetSoftCell, asset));
        writer.WriteBool(!asset.IsNull());
        if (!asset.IsNull()) {
            References().WriteAsset(writer, asset);
            WriteBytes(node, cell + offsetof(NetSoftCell, path), writer);
        }

        return;
    }
    case NetValueForm::Struct:
        writeEntries(cell, 1);
        return;
    case NetValueForm::List:
    case NetValueForm::Set:
    case NetValueForm::Map: {
        const auto* block = Load<NetStateBlock*>(cell);
        const uint32 count = block != nullptr ? block->count : 0;
        writer.WriteBounded(count, node.maxCount);
        if (count != 0) {
            writeEntries(block->Data(), count);
        }

        return;
    }
    case NetValueForm::Optional: {
        const bool present = Load<uint8>(cell) != 0;
        writer.WriteBool(present);
        writeEntries(cell, present ? 1 : 0);
        return;
    }
    case NetValueForm::FixedArray:
        writeEntries(cell, node.maxCount);
        return;
    case NetValueForm::KeyedMap:
    case NetValueForm::KeyedSet:
        WriteKeyed(node, cell, 0, writer, audience);
        return;
    }
}

void NetValueOps::WriteBytes(const NetValueNode& node, const uint8* cell,
                             NetBitWriter& writer) noexcept {
    const auto* block = Load<NetStateBlock*>(cell);
    writer.WriteBounded(block != nullptr ? block->size : 0, node.maxCount);
    if (block != nullptr) {
        writer.WriteBytes(block->Bytes());
    }
}

Result<void> NetValueOps::ReadBytes(const NetValueNode& node, NetBitReader& reader,
                                    uint8* cell) noexcept {
    const auto size = static_cast<uint32>(reader.ReadBounded(node.maxCount));
    if (reader.HasFailed() || size == 0) {
        return Result<void>::Success();
    }

    // 짧은 패킷이 큰 길이를 적어 할당만 시키지 못하게 먼저 본다.
    if (reader.RemainingBits() / NetBitsPerByte < size) {
        reader.MarkFailed();
        return Result<void>::Success();
    }

    auto block = AllocateBlock(size, size);
    if (!block) {
        return Result<void>::Failure(block.Error());
    }

    Store(cell, block.Value());
    reader.ReadBytes(Span<uint8>(block.Value()->Data(), size));
    const Span<const uint8> bytes = block.Value()->Bytes();
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    const bool valid = node.form == NetValueForm::Text ? text_cell::IsValid(bytes)
                                                       : static_cast<bool>(text.ValidateUtf8());
    if (!valid) {
        reader.MarkFailed();
    }

    return Result<void>::Success();
}

Result<void> NetValueOps::Read(const NetValueNode& node, NetBitReader& reader, uint8* cell,
                               NetAudience audience) noexcept {
    switch (node.form) {
    case NetValueForm::None:
        break;
    case NetValueForm::Bool:
        Store<uint8>(cell, reader.ReadBool() ? 1 : 0);
        break;
    case NetValueForm::Integer:
        ReadInteger(node, reader, cell);
        break;
    case NetValueForm::RangedInteger:
        scalar_cell::StoreUnsigned(node.stateSize, cell, reader.ReadBounded(node.span));
        break;
    case NetValueForm::Enumeration: {
        const uint64 offset = reader.ReadBounded(node.span);
        if (!IsDeclaredEnumValue(*node.enumeration, static_cast<int64>(node.minimum + offset))) {
            reader.MarkFailed();
        }

        scalar_cell::StoreUnsigned(node.stateSize, cell, offset);
        break;
    }
    case NetValueForm::Real:
    case NetValueForm::Vector:
    case NetValueForm::Rotation:
    case NetValueForm::Angles:
        real_cell::Read(node, WireEncoding(node, audience), reader, cell);
        break;
    case NetValueForm::Guid: {
        Guid id;
        id.high = reader.ReadBits(NetMaxFieldBits);
        id.low = reader.ReadBits(NetMaxFieldBits);
        Store(cell, id);
        break;
    }
    case NetValueForm::Name:
        return Keep(References().ReadName(reader),
                    [&](rocks::Name name) noexcept { scalar_cell::StoreName(name, cell); });
    case NetValueForm::Object:
        return Keep(References().ReadObject(reader),
                    [&](const NetObjectReference& reference) noexcept {
                        if (node.numberedObjects && reference.IsPlaced()) {
                            reader.MarkFailed();
                            return;
                        }

                        Store(cell, reference);
                    });
    case NetValueForm::Asset:
        return Keep(References().ReadAsset(reader),
                    [&](AssetId asset) noexcept { Store(cell, asset); });
    case NetValueForm::Class:
        return Keep(References().ReadClass(reader),
                    [&](TypeId type) noexcept { Store(cell, type); });
    case NetValueForm::String:
    case NetValueForm::Text:
        return ReadBytes(node, reader, cell);
    case NetValueForm::SoftObject: {
        if (!reader.ReadBool()) {
            break;
        }

        auto asset = References().ReadAsset(reader);
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        if (asset.Value().IsNull()) {
            reader.MarkFailed(); // null은 앞의 bit로 온다
            break;
        }

        Store(cell + offsetof(NetSoftCell, asset), asset.Value());
        return ReadBytes(node, reader, cell + offsetof(NetSoftCell, path));
    }
    case NetValueForm::Struct:
        for (uint32 index = 0; index < node.childCount && !reader.HasFailed(); ++index) {
            const NetValueNode& member = Child(node, index);
            if (auto done = Read(member, reader, cell + member.stateOffset, audience); !done) {
                return done;
            }
        }

        break;
    case NetValueForm::List:
    case NetValueForm::Set:
    case NetValueForm::Map:
    case NetValueForm::Optional:
    case NetValueForm::FixedArray:
        return ReadEntries(node, reader, cell, audience);
    case NetValueForm::KeyedMap:
    case NetValueForm::KeyedSet:
        // 이전 상태가 있어야 읽을 수 있다. 필드 자체로만 있으므로 NetSchema가 ReadKeyed로 읽는다.
        platform::Fatal("NetSchema: a keyed container is read together with its state");
    }

    return Result<void>::Success();
}

Result<void> NetValueOps::ReadEntries(const NetValueNode& node, NetBitReader& reader, uint8* cell,
                                      NetAudience audience) noexcept {
    uint8* entries = cell;
    usize count = node.maxCount;
    if (node.form == NetValueForm::Optional) {
        const bool present = reader.ReadBool();
        Store<uint8>(cell, present ? 1 : 0);
        count = present ? 1 : 0;
    } else if (node.form != NetValueForm::FixedArray) {
        count = static_cast<usize>(reader.ReadBounded(node.maxCount));
        if (reader.HasFailed() || count == 0) {
            return Result<void>::Success();
        }

        // 짧은 패킷이 큰 원소 수를 적어 할당만 시키지 못하게 먼저 본다. 열거자가 하나인 enum처럼
        // bit를 쓰지 않는 원소가 아니면 원소마다 1 bit는 쓴다.
        uint64 entryBits = 0;
        for (uint32 child = 0; child < node.childCount; ++child) {
            entryBits += Child(node, child).maxBits;
        }

        if (entryBits != 0 && count > reader.RemainingBits()) {
            reader.MarkFailed();
            return Result<void>::Success();
        }

        auto block = AllocateBlock(static_cast<uint32>(count), count * node.entrySize);
        if (!block) {
            return Result<void>::Failure(block.Error());
        }

        Store(cell, block.Value());
        entries = block.Value()->Data();
    }

    // 쓰는 쪽은 키를 정렬하고 겹치지 않게 한다.
    const bool keyed = node.form == NetValueForm::Set || node.form == NetValueForm::Map;
    for (usize index = 0; index < count && !reader.HasFailed(); ++index) {
        uint8* entry = entries + index * node.entrySize;
        for (uint32 child = 0; child < node.childCount && !reader.HasFailed(); ++child) {
            const NetValueNode& part = Child(node, child);
            if (auto done = Read(part, reader, entry + part.stateOffset, audience); !done) {
                return done;
            }
        }

        if (keyed && index != 0 && !reader.HasFailed()) {
            const NetValueNode& key = Child(node, 0);
            const uint8* current = entry + key.stateOffset;
            if (CompareKeys(key, current - node.entrySize, current) >= 0) {
                reader.MarkFailed();
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::net
