#include <TestSupport/Test.h>
#include <Base/NumericLimits.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <NetBase/NetTick.h>

namespace rocks::net::test {
namespace net_bit_tests_file {

TEST(NetBits_RangeWidth) {
    CHECK(NetBitsForRange(0) == 0);
    CHECK(NetBitsForRange(1) == 1);
    CHECK(NetBitsForRange(2) == 2);
    CHECK(NetBitsForRange(255) == 8);
    CHECK(NetBitsForRange(256) == 9);
    CHECK(NetBitsForRange(NumericLimits<uint64>::Max()) == 64);
    CHECK(NetLowBitMask(0) == 0 && NetLowBitMask(1) == 1);
    CHECK(NetLowBitMask(64) == NumericLimits<uint64>::Max());
}

TEST(NetBits_LayoutIsLowBitFirstAndLittleEndian) {
    uint8 bytes[8] = {};
    NetBitWriter writer{Span<uint8>(bytes)};
    writer.WriteBool(true);
    writer.WriteBits(0b01, 2);
    writer.WriteBits(0b11111, 5);
    writer.WriteBits(0x1234, 16);
    CHECK(writer.BitPosition() == 24 && writer.ByteCount() == 3);
    CHECK(bytes[0] == 0b11111011);
    CHECK(bytes[1] == 0x34 && bytes[2] == 0x12);
}

TEST(NetBits_RoundTripsEveryWidthAtEveryOffset) {
    constexpr uint64 Pattern = 0xA5C3'9F01'7E6B'D248;
    for (uint32 offset = 0; offset < NetBitsPerByte; ++offset) {
        for (uint32 width = 0; width <= NetMaxFieldBits; ++width) {
            uint8 bytes[16];
            platform::MemorySet(bytes, 0xFF, sizeof(bytes));
            NetBitWriter writer{Span<uint8>(bytes)};
            writer.WriteBits(0, offset);
            writer.WriteBits(Pattern, width);
            writer.WriteBool(true);
            REQUIRE(!writer.HasOverflowed());

            NetBitReader reader(writer.View());
            CHECK(reader.ReadBits(offset) == 0);
            CHECK(reader.ReadBits(width) == (Pattern & NetLowBitMask(width)));
            CHECK(reader.ReadBool());
            CHECK(!reader.HasFailed());
        }
    }
}

TEST(NetBits_VariableIntegersRoundTrip) {
    const uint64 values[] = {0,
                             1,
                             127,
                             128,
                             16383,
                             16384,
                             uint64{1} << 62,
                             NumericLimits<uint64>::Max() - 1,
                             NumericLimits<uint64>::Max()};
    for (const uint64 value : values) {
        uint8 bytes[16];
        NetBitWriter writer{Span<uint8>(bytes)};
        writer.WriteBool(true);
        writer.WriteVarUInt(value);
        writer.WriteVarInt(static_cast<int64>(value));
        writer.WriteBits(0, 3);
        REQUIRE(value > (uint64{1} << 40) || !writer.HasOverflowed());
        if (writer.HasOverflowed()) {
            continue;
        }

        NetBitReader reader(writer.View());
        CHECK(reader.ReadBool());
        CHECK(reader.ReadVarUInt() == value);
        CHECK(reader.ReadVarInt() == static_cast<int64>(value));
        CHECK(!reader.HasFailed());
    }

    uint8 bytes[10];
    NetBitWriter longest{Span<uint8>(bytes)};
    longest.WriteVarUInt(NumericLimits<uint64>::Max());
    CHECK(!longest.HasOverflowed() && longest.BitPosition() == 80);
    NetBitReader reader(longest.View());
    CHECK(reader.ReadVarUInt() == NumericLimits<uint64>::Max() && !reader.HasFailed());

    NetBitWriter lowest{Span<uint8>(bytes)};
    lowest.WriteVarInt(NumericLimits<int64>::Min());
    NetBitReader lowestReader(lowest.View());
    CHECK(lowestReader.ReadVarInt() == NumericLimits<int64>::Min() && !lowestReader.HasFailed());
}

TEST(NetBits_VariableIntegerRejectsOverflowAndRedundantForms) {
    // 열째 묶음의 둘째 bit는 65번째 bit다.
    uint8 tooLarge[10];
    platform::MemorySet(tooLarge, 0xFF, sizeof(tooLarge));
    tooLarge[9] = 0b100;
    NetBitReader large{Span<const uint8>(tooLarge)};
    CHECK(large.ReadVarUInt() == 0 && large.HasFailed());

    uint8 endless[16];
    platform::MemorySet(endless, 0x01, sizeof(endless));
    NetBitReader endlessReader{Span<const uint8>(endless)};
    CHECK(endlessReader.ReadVarUInt() == 0 && endlessReader.HasFailed());

    // 1을 두 묶음으로 쓴 표기다(첫 묶음 1 + 이어짐, 둘째 묶음 0).
    const uint8 redundant[] = {0b11, 0};
    NetBitReader redundantReader{Span<const uint8>(redundant)};
    CHECK(redundantReader.ReadVarUInt() == 0 && redundantReader.HasFailed());
    CHECK(redundantReader.BitPosition() == 0);
}

TEST(NetBits_OverflowWritesNothingAndSticks) {
    uint8 bytes[2] = {};
    NetBitWriter writer{Span<uint8>(bytes)};
    writer.WriteBits(0x1FF, 9);
    const NetBitMark mark = writer.Mark();
    writer.WriteBits(0x55, 7);
    CHECK(writer.RemainingBits() == 0 && !writer.HasOverflowed());
    writer.WriteBool(true);
    CHECK(writer.HasOverflowed() && writer.BitPosition() == 16);
    writer.WriteBits(0, 0);
    CHECK(writer.HasOverflowed());

    writer.RollBack(mark);
    CHECK(!writer.HasOverflowed() && writer.BitPosition() == 9);
    // 되돌린 자리는 0이다.
    CHECK(bytes[0] == 0xFF && bytes[1] == 0x01);
    writer.WriteBits(0b10, 2);
    CHECK(bytes[1] == 0b101);

    // 여러 묶음 가운데 앞의 것만 남기지 않는다.
    const usize position = writer.BitPosition();
    writer.WriteVarUInt(0);
    CHECK(writer.HasOverflowed() && writer.BitPosition() == position);

    uint8 room[2] = {};
    NetBitWriter partial{Span<uint8>(room)};
    partial.WriteBits(0, 4);
    partial.WriteVarUInt(300);
    CHECK(partial.HasOverflowed() && partial.BitPosition() == 4);
    CHECK(room[0] == 0 && room[1] == 0);
    NetBitWriter wide{Span<uint8>(room)};
    wide.WriteBits(0, 65);
    CHECK(wide.HasOverflowed());
}

TEST(NetBits_BoundedRejectsOutOfRangeOnBothSides) {
    uint8 bytes[4] = {};
    NetBitWriter writer{Span<uint8>(bytes)};
    writer.WriteBounded(5, 5);
    CHECK(writer.BitPosition() == 3 && !writer.HasOverflowed());
    writer.WriteBounded(6, 5);
    CHECK(writer.HasOverflowed());

    const uint8 seven[] = {0b111};
    NetBitReader reader{Span<const uint8>(seven)};
    CHECK(reader.ReadBounded(5) == 0 && reader.HasFailed());
    NetBitReader exact{Span<const uint8>(seven)};
    CHECK(exact.ReadBounded(7) == 7 && !exact.HasFailed());
    CHECK(exact.ReadBounded(0) == 0 && exact.BitPosition() == 3);
}

TEST(NetBits_ReaderFailureSticksAndReturnsZero) {
    const uint8 bytes[] = {0xFF, 0xFF};
    NetBitReader reader{Span<const uint8>(bytes)};
    CHECK(reader.ReadBits(12) == 0xFFF);
    CHECK(reader.ReadBits(5) == 0 && reader.HasFailed());
    CHECK(reader.ReadBits(1) == 0 && !reader.ReadBool());
    CHECK(reader.ReadVarUInt() == 0 && reader.TakeBytes(0).IsEmpty());
    CHECK(reader.RemainingBits() == 0 && reader.BitPosition() == 12);
    uint8 target[2] = {7, 7};
    reader.ReadBytes(Span<uint8>(target));
    CHECK(target[0] == 0 && target[1] == 0);

    NetBitReader empty;
    CHECK(!empty.HasFailed() && empty.RemainingBits() == 0);
    empty.ReadBytes({});
    CHECK(!empty.HasFailed());
    CHECK(empty.ReadBits(1) == 0 && empty.HasFailed());
}

TEST(NetBits_BytesRoundTripAlignedAndUnaligned) {
    uint8 source[23];
    for (usize index = 0; index < sizeof(source); ++index) {
        source[index] = static_cast<uint8>(index * 37 + 11);
    }

    for (uint32 offset = 0; offset < NetBitsPerByte; ++offset) {
        uint8 bytes[24];
        NetBitWriter writer{Span<uint8>(bytes)};
        writer.WriteBits(~uint64{0}, offset);
        writer.WriteBytes(Span<const uint8>(source));
        REQUIRE(!writer.HasOverflowed());
        CHECK(writer.BitPosition() == sizeof(source) * NetBitsPerByte + offset);

        NetBitReader reader(writer.View());
        CHECK(reader.ReadBits(offset) == NetLowBitMask(offset));
        uint8 target[sizeof(source)] = {};
        reader.ReadBytes(Span<uint8>(target));
        CHECK(platform::MemoryEquals(source, target, sizeof(source)) && !reader.HasFailed());

        writer.WriteBytes(Span<const uint8>(source));
        CHECK(writer.HasOverflowed());
        CHECK(writer.BitPosition() == sizeof(source) * NetBitsPerByte + offset);
    }
}

TEST(NetBits_AlignmentPaddingMustBeZero) {
    uint8 bytes[4] = {};
    NetBitWriter writer{Span<uint8>(bytes)};
    writer.WriteBits(1, 3);
    writer.AlignToByte();
    writer.AlignToByte();
    CHECK(writer.BitPosition() == 8);
    writer.WriteBits(0xAB, 8);

    NetBitReader reader(writer.View());
    CHECK(reader.ReadBits(3) == 1);
    CHECK(reader.TakeBytes(1).IsEmpty() && reader.HasFailed()); // 경계가 아니다

    NetBitReader aligned(writer.View());
    CHECK(aligned.ReadBits(3) == 1);
    aligned.AlignToByte();
    const Span<const uint8> taken = aligned.TakeBytes(1);
    CHECK(taken.Size() == 1 && taken[0] == 0xAB && !aligned.HasFailed());

    bytes[0] |= 0x80;
    NetBitReader dirty(writer.View());
    (void)dirty.ReadBits(3);
    dirty.AlignToByte();
    CHECK(dirty.HasFailed());
}

TEST(NetBits_PatchOnlyInsideWrittenRange) {
    uint8 bytes[4] = {};
    NetBitWriter writer{Span<uint8>(bytes)};
    writer.WriteBits(0b111, 3);
    const usize position = writer.BitPosition();
    writer.WriteBits(0b1111111111, 10);
    writer.WriteBool(true);
    writer.PatchBits(position, 0x155, 10);
    CHECK(!writer.HasOverflowed());

    NetBitReader reader(writer.View());
    CHECK(reader.ReadBits(3) == 0b111 && reader.ReadBits(10) == 0x155 && reader.ReadBool());

    writer.PatchBits(position + 2, 0, 10);
    CHECK(writer.HasOverflowed());
}

TEST(NetBits_FloatsKeepTheirBits) {
    uint8 bytes[16];
    NetBitWriter writer{Span<uint8>(bytes)};
    writer.WriteBool(true);
    writer.WriteFloat(-0.0F);
    writer.WriteDouble(1.0 / 3.0);
    NetBitReader reader(writer.View());
    (void)reader.ReadBool();
    CHECK(platform::BitCast<uint32>(reader.ReadFloat()) == platform::BitCast<uint32>(-0.0F));
    CHECK(reader.ReadDouble() == 1.0 / 3.0);
}

TEST(NetBits_RandomInputNeverReadsOutside) {
    // 임의의 byte를 임의의 순서로 읽는다. 실패하거나 범위 안이어야 한다(Span·배열 밖 접근은 없다).
    RandomStream random(rocks::test::CurrentSeed());
    for (uint32 round = 0; round < 2000; ++round) {
        uint8 bytes[24];
        for (uint8& value : bytes) {
            value = static_cast<uint8>(random.NextUInt32());
        }

        const usize size = random.NextUInt32Below(sizeof(bytes) + 1);
        NetBitReader reader(Span<const uint8>(bytes, size));
        for (uint32 step = 0; step < 32; ++step) {
            switch (random.NextUInt32Below(7)) {
            case 0:
                (void)reader.ReadBits(random.NextUInt32Below(70));
                break;
            case 1:
                (void)reader.ReadVarUInt();
                break;
            case 2:
                CHECK(reader.ReadBounded(9) <= 9);
                break;
            case 3:
                reader.AlignToByte();
                break;
            case 4: {
                uint8 target[8];
                reader.ReadBytes(Span<uint8>(target, random.NextUInt32Below(9)));
                break;
            }
            case 5:
                (void)reader.TakeBytes(random.NextUInt32Below(30));
                break;
            default:
                reader.SkipBits(random.NextUInt32Below(40));
                break;
            }

            CHECK(reader.BitPosition() <= size * NetBitsPerByte);
        }
    }
}

// bit 하나를 byte 하나에 둔 것과 견준다. 여러 byte를 한꺼번에 읽고 쓰는 길이 buffer의 끝과 되돌린
// 자리에서 어긋나지 않는지 본다.
TEST(NetBits_RandomWritesMatchPlainBits) {
    constexpr usize MaxBytes = 40;
    constexpr uint8 Guard = 0xC9;
    RandomStream random(rocks::test::CurrentSeed());
    uint32 filled = 0;
    uint32 overflowed = 0;
    for (uint32 round = 0; round < 3000; ++round) {
        const usize size = random.NextUInt32Below(MaxBytes + 1);
        uint8 bytes[MaxBytes + sizeof(uint64)];
        platform::MemorySet(bytes, Guard, sizeof(bytes));
        uint8 plain[MaxBytes * NetBitsPerByte] = {};
        usize count = 0;
        NetBitWriter writer{Span<uint8>(bytes, size)};
        NetBitMark mark = writer.Mark();
        const auto add = [&](uint64 value, uint32 width) noexcept {
            for (uint32 bit = 0; bit < width; ++bit) {
                plain[count++] = static_cast<uint8>(value >> bit & 1);
            }
        };
        for (uint32 step = 0; step < 24; ++step) {
            const uint64 value = uint64{random.NextUInt32()} << 32 | random.NextUInt32();
            const usize room = size * NetBitsPerByte - count;
            switch (random.NextUInt32Below(6)) {
            case 0: {
                uint8 source[MaxBytes];
                for (uint8& byte : source) {
                    byte = static_cast<uint8>(random.NextUInt32());
                }

                const usize length =
                    random.NextUInt32Below(static_cast<uint32>(room / NetBitsPerByte) + 1);
                writer.WriteBytes(Span<const uint8>(source, length));
                for (usize index = 0; index < length; ++index) {
                    add(source[index], NetBitsPerByte);
                }

                break;
            }
            case 1:
                mark = writer.Mark();
                break;
            case 2:
                writer.RollBack(mark);
                while (count > mark.bitPosition) {
                    plain[--count] = 0;
                }

                break;
            case 3: {
                const uint32 width = random.NextUInt32Below(NetMaxFieldBits + 1);
                if (width <= count) {
                    const usize at = random.NextUInt32Below(static_cast<uint32>(count - width) + 1);
                    writer.PatchBits(at, value, width);
                    for (uint32 bit = 0; bit < width; ++bit) {
                        plain[at + bit] = static_cast<uint8>(value >> bit & 1);
                    }
                }

                break;
            }
            default: {
                const uint32 width = random.NextUInt32Below(NetMaxFieldBits + 1);
                if (width <= room) {
                    writer.WriteBits(value, width); // 위의 bit는 버린다
                    add(value, width);
                    break;
                }

                // 레코드가 패킷에 들어가지 않은 때다. 여러 값을 쓴 뒤에 넘치고 통째로 되돌린다.
                writer.WriteBits(value, width);
                writer.WriteBytes(Span<const uint8>(bytes, 1));
                REQUIRE((writer.HasOverflowed() && writer.BitPosition() == count));
                writer.RollBack(mark);
                while (count > mark.bitPosition) {
                    plain[--count] = 0;
                }

                ++overflowed;
                break;
            }
            }

            REQUIRE((!writer.HasOverflowed() && writer.BitPosition() == count));
        }

        filled += count + NetBitsPerByte > size * NetBitsPerByte ? 1 : 0;
        // 쓴 것의 뒤는 0이고, buffer의 밖은 그대로다.
        bool isSame = true;
        for (usize bit = 0; bit < size * NetBitsPerByte; ++bit) {
            isSame = isSame && (bytes[bit / NetBitsPerByte] >> (bit % NetBitsPerByte) & 1) ==
                                   (bit < count ? plain[bit] : 0);
        }

        for (usize index = size; index < sizeof(bytes); ++index) {
            isSame = isSame && bytes[index] == Guard;
        }

        REQUIRE(isSame);
        NetBitReader reader(Span<const uint8>(bytes, size));
        for (usize at = 0; at < size * NetBitsPerByte;) {
            const usize left = size * NetBitsPerByte - at;
            const uint32 width =
                math::Min(random.NextUInt32Below(NetMaxFieldBits + 1), static_cast<uint32>(left));
            uint64 expected = 0;
            for (uint32 bit = 0; bit < width; ++bit) {
                expected |= uint64{plain[at + bit]} << bit;
            }

            isSame = isSame && reader.ReadBits(width) == expected;
            at += width;
        }

        REQUIRE((isSame && !reader.HasFailed() && reader.RemainingBits() == 0));
    }

    // 끝까지 채운 것이 있어야 한꺼번에 쓰지 못하는 자리를 본 것이다.
    CHECK((filled > 300 && overflowed > 3000));
}

TEST(NetTick_ArithmeticAndWire) {
    NetTick tick(10);
    CHECK(tick - NetTick(12) == -2 && tick + 2 == NetTick(12));
    CHECK(!NetTick().IsValid() && tick.IsValid());
    CHECK(NetTick::FromWire(tick.ToWire()) == tick);
    CHECK(++tick == NetTick(11) && tick > NetTick(10) && tick <= NetTick(11));
    CHECK(LastUsableNetSequence(60) == uint64{NumericLimits<uint32>::Max()} - 216'000);
    CHECK(NetRevision(3) < NetRevision(4) && !NetRevision().IsValid());
}

} // namespace net_bit_tests_file
} // namespace rocks::net::test
