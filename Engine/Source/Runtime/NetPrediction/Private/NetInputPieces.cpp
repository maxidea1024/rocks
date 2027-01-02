#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>
#include <NetPrediction/NetInputPieces.h>

namespace rocks::net {
namespace {

constexpr uint32 CountBits = 5;
constexpr uint32 SlotBits = 8;
constexpr uint32 LengthBits = 10;

static_assert(NetMaxInputBits < 1U << LengthBits && NetMaxInputMembers < 1U << CountBits);

constexpr usize BytesFor(usize bits) noexcept {
    return (bits + NetBitsPerByte - 1) / NetBitsPerByte;
}

static_assert(NetMaxInputMembers * BytesFor(NetMaxInputBits) <= NumericLimits<uint16>::Max());

void CopyBits(NetBitReader& from, NetBitWriter& to, usize bits) noexcept {
    while (bits > 0) {
        const auto count = static_cast<uint32>(math::Min(bits, usize{NetMaxFieldBits}));
        to.WriteBits(from.ReadBits(count), count);
        bits -= count;
    }
}

} // namespace

NetInputPieces::NetInputPieces() noexcept : pieces_(NetAllocator()), bytes_(NetAllocator()) {
}

void NetInputPieces::Clear() noexcept {
    pieces_.Clear();
    bytes_.Clear();
}

Result<void> NetInputPieces::TryAdd(uint8 slot, const NetInputSchema& schema,
                                    Span<const uint8> state,
                                    const NetValueContext& context) noexcept {
    ROCKS_ASSERT(pieces_.Size() < NetMaxInputMembers);
    const usize offset = bytes_.Size();
    if (auto reserved = pieces_.TryEnsureCapacity(pieces_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto sized = bytes_.TryResize(offset + BytesFor(schema.MaxBits())); !sized) {
        return sized;
    }

    NetBitWriter writer(Span<uint8>(bytes_.Data() + offset, bytes_.Size() - offset));
    schema.Write(state, writer, context);
    ROCKS_ASSERT(!writer.HasOverflowed());
    if (auto sized = bytes_.TryResize(offset + writer.ByteCount()); !sized) {
        return sized;
    }

    return pieces_.TryPushBack(NetInputPiece{.slot = slot,
                                             .bitLength = static_cast<uint16>(writer.BitPosition()),
                                             .offset = static_cast<uint16>(offset)});
}

void NetInputPieces::Write(NetBitWriter& writer) const noexcept {
    writer.WriteBits(pieces_.Size(), CountBits);
    for (const NetInputPiece& piece : pieces_) {
        writer.WriteBits(piece.slot, SlotBits);
        writer.WriteBits(piece.bitLength, LengthBits);
        NetBitReader body(
            Span<const uint8>(bytes_.Data() + piece.offset, BytesFor(piece.bitLength)));
        CopyBits(body, writer, piece.bitLength);
    }
}

usize NetInputPieces::BitCount() const noexcept {
    usize bits = CountBits;
    for (const NetInputPiece& piece : pieces_) {
        bits += SlotBits + LengthBits + piece.bitLength;
    }

    return bits;
}

bool NetInputPieces::Skip(NetBitReader& reader) noexcept {
    const uint64 count = reader.ReadBits(CountBits);
    if (count > NetMaxInputMembers) {
        reader.MarkFailed();
    }

    uint8 slots[NetMaxInputMembers]{};
    for (uint32 index = 0; index < count && !reader.HasFailed(); ++index) {
        slots[index] = static_cast<uint8>(reader.ReadBits(SlotBits));
        reader.SkipBits(reader.ReadBits(LengthBits));
        for (uint32 before = 0; before < index; ++before) {
            if (slots[before] == slots[index]) {
                reader.MarkFailed();
            }
        }
    }

    return !reader.HasFailed();
}

Result<void> NetInputPieces::TryRead(NetBitReader& reader) noexcept {
    Clear();
    NetBitReader ahead = reader;
    if (!Skip(ahead)) {
        reader.MarkFailed();
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const auto count = static_cast<usize>(reader.ReadBits(CountBits));
    Result<void> done = pieces_.TryEnsureCapacity(count);
    for (usize index = 0; index < count && done; ++index) {
        NetInputPiece piece{.slot = static_cast<uint8>(reader.ReadBits(SlotBits)),
                            .bitLength = static_cast<uint16>(reader.ReadBits(LengthBits)),
                            .offset = static_cast<uint16>(bytes_.Size())};
        done = bytes_.TryResize(piece.offset + BytesFor(piece.bitLength));
        if (done) {
            NetBitWriter body(Span<uint8>(bytes_.Data() + piece.offset, BytesFor(piece.bitLength)));
            CopyBits(reader, body, piece.bitLength);
            done = pieces_.TryPushBack(piece);
        }
    }

    if (!done) {
        Clear();
    }

    return done;
}

Result<void> NetInputPieces::ReadState(uint8 slot, const NetInputSchema& schema, Span<uint8> state,
                                       const NetValueContext& context) const noexcept {
    for (const NetInputPiece& piece : pieces_) {
        if (piece.slot != slot) {
            continue;
        }

        NetBitReader reader(
            Span<const uint8>(bytes_.Data() + piece.offset, BytesFor(piece.bitLength)));
        if (auto done = schema.Read(reader, state, context); !done) {
            return done;
        }

        return reader.BitPosition() == piece.bitLength
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::CorruptData);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::net
