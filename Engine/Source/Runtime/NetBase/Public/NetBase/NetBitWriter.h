#pragma once

#include <Base/Endian.h>
#include <Base/NumericLimits.h>
#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <NetBase/NetBits.h>
#include <Platform/Memory.h>

namespace rocks::net {

// 고정 buffer에 bit 단위로 채워 쓰는 도구다(Docs/Design/GameNetworking 2.8·3.5절). 패킷 본문과
// frame을 만들 때 쓴다. byte 단위 외부 형식은 Core의 ByteWriter를 쓴다.
//
// 배치: 첫 bit가 첫 byte의 최하위 bit다. 여러 bit 값은 하위 bit부터 쓴다. 그래서 byte 경계에서 쓴
// 16·32·64 bit 값은 little-endian과 같고, 결과는 CPU의 byte 순서와 무관하다.
//
// 넘침은 이어진다. 남은 자리보다 큰 쓰기는 아무것도 쓰지 않고 HasOverflowed를 세우며, 그 뒤의
// 쓰기도 모두 무시한다. 그래서 레코드 하나를 이어서 쓰고 마지막에 한 번 본 뒤, 넘쳤으면 표시한
// 자리로 되돌린다:
//   const NetBitMark mark = writer.Mark();
//   WriteRecord(writer, object);
//   if (writer.HasOverflowed()) {
//       writer.RollBack(mark);     // 넘침 표시도 지워진다. 다음 패킷에 쓴다
//   }
//
// 이미 쓴 자리 뒤의 bit는 언제나 0이다(되돌릴 때 지운다). 그래서 본문 끝의 남는 bit가 이전 내용이나
// 초기화하지 않은 메모리를 싣지 않는다.
//
// 수명: buffer를 빌린다. 할당하지 않는다. 한 writer는 한 스레드가 쓴다.
struct NetBitMark {
    usize bitPosition = 0;
    bool overflowed = false;
};

class ROCKS_NETBASE_API NetBitWriter {
public:
    // buffer 전체를 0으로 지우고 시작한다.
    explicit NetBitWriter(Span<uint8> buffer) noexcept
        : data_(buffer.Data()), bitCapacity_(buffer.Size() * NetBitsPerByte) {
        platform::MemoryZero(buffer.Data(), buffer.Size());
    }

    NetBitWriter(const NetBitWriter&) = delete;
    NetBitWriter& operator=(const NetBitWriter&) = delete;

    bool HasOverflowed() const noexcept {
        return overflowed_;
    }

    // 지금까지 쓴 bit 수다. 넘친 뒤에는 넘치기 직전 위치에 머문다.
    usize BitPosition() const noexcept {
        return bitPosition_;
    }

    usize BitCapacity() const noexcept {
        return bitCapacity_;
    }

    usize RemainingBits() const noexcept {
        return overflowed_ ? 0 : bitCapacity_ - bitPosition_;
    }

    // 쓴 bit를 담는 byte 수다(마지막 byte의 남는 bit는 0).
    usize ByteCount() const noexcept {
        return (bitPosition_ + NetBitsPerByte - 1) / NetBitsPerByte;
    }

    // 쓴 내용이다. 다음 쓰기·되돌리기 전까지 유효하다.
    Span<const uint8> View() const noexcept {
        return Span<const uint8>(data_, ByteCount());
    }

    // value의 하위 bitCount bit를 쓴다. bitCount는 0–64다(넘으면 넘침으로 처리한다). value의 그 위
    // bit는 무시한다.
    void WriteBits(uint64 value, uint32 bitCount) noexcept {
        if (overflowed_ || bitCount > NetMaxFieldBits || bitCount > bitCapacity_ - bitPosition_) {
            overflowed_ = true;
            return;
        }

        AppendBits(value & NetLowBitMask(bitCount), bitCount);
    }

    // 1 bit다.
    void WriteBool(bool value) noexcept {
        WriteBits(value ? 1 : 0, 1);
    }

    // [0, maximum] 범위의 값을 그 범위에 필요한 bit 수로 쓴다. 읽는 쪽은 같은 maximum으로 읽는다.
    // value가 maximum보다 크면 넘침으로 처리한다(읽는 쪽이 범위 밖 값으로 거절할 패킷을 만들지
    // 않는다).
    void WriteBounded(uint64 value, uint64 maximum) noexcept {
        if (value > maximum) {
            overflowed_ = true;
            return;
        }

        WriteBits(value, NetBitsForRange(maximum));
    }

    // 가변 길이 부호 없는 정수다. 7 bit 묶음마다 이어짐 bit 하나가 앞에 붙는다. 0–127은 8 bit, 64
    // bit 최댓값은 80 bit다. byte 경계가 아니어도 된다.
    void WriteVarUInt(uint64 value) noexcept {
        const NetBitMark mark = Mark();
        do {
            const uint64 group = value & NetLowBitMask(NetVarIntGroupBits);
            value >>= NetVarIntGroupBits;
            WriteBits((group << 1) | (value != 0 ? 1 : 0), NetVarIntGroupBits + 1);
        } while (value != 0 && !overflowed_);

        if (overflowed_) {
            // 앞 묶음만 남기지 않는다.
            RollBack(mark);
            overflowed_ = true;
        }
    }

    // 가변 길이 부호 있는 정수다(zigzag). 절댓값이 작을수록 짧다.
    void WriteVarInt(int64 value) noexcept {
        const uint64 bits = static_cast<uint64>(value);
        WriteVarUInt((bits << 1) ^ (value < 0 ? NumericLimits<uint64>::Max() : 0));
    }

    // IEEE-754 bit 표현 그대로다(NaN과 부호 있는 0을 보존한다). 받는 쪽이 유한한지 따로 검사한다.
    void WriteFloat(float value) noexcept {
        WriteBits(platform::BitCast<uint32>(value), sizeof(uint32) * NetBitsPerByte);
    }

    void WriteDouble(double value) noexcept {
        WriteBits(platform::BitCast<uint64>(value), sizeof(uint64) * NetBitsPerByte);
    }

    // bytes를 지금 위치에 쓴다. byte 경계면 복사 한 번이고 아니면 4 byte씩 밀어 쓴다. 길이는 싣지
    // 않는다. 전부 들어가지 않으면 하나도 쓰지 않고 넘침이다.
    void WriteBytes(Span<const uint8> bytes) noexcept;

    // 다음 byte 경계까지 0을 채운다. 이미 경계면 아무것도 하지 않는다.
    void AlignToByte() noexcept {
        const usize aligned = ByteCount() * NetBitsPerByte;
        if (!overflowed_) {
            bitPosition_ = aligned;
        }
    }

    NetBitMark Mark() const noexcept {
        return NetBitMark{bitPosition_, overflowed_};
    }

    // Mark 때의 상태로 돌아간다. 그 뒤에 쓴 bit는 0으로 지운다. mark는 이 writer가 낸 것이고 지금
    // 위치보다 뒤가 아니어야 한다(뒤면 아무것도 하지 않는다).
    void RollBack(NetBitMark mark) noexcept;

    // 이미 쓴 자리의 값을 고친다(뒤에서 채우는 길이·개수). [bitPosition, bitPosition + bitCount)가
    // 쓴 범위 안이어야 하며 아니면 넘침으로 처리한다.
    void PatchBits(usize bitPosition, uint64 value, uint32 bitCount) noexcept;

private:
    static constexpr uint32 WordBits = sizeof(uint64) * NetBitsPerByte;

    // 끝에 붙인다. 범위와 상위 bit는 호출자가 검사했다. 끝의 뒤는 언제나 0이므로 걸친 byte만 읽고 8
    // byte를 한꺼번에 쓴다. 뒤까지 읽으면 방금 쓴 것과 어긋나게 겹쳐 CPU가 그 쓰기를 기다린다. 9
    // byte에 걸치거나 buffer의 끝이면 1 byte씩 쓴다.
    void AppendBits(uint64 value, uint32 bitCount) noexcept {
        const usize byte = bitPosition_ / NetBitsPerByte;
        const uint32 offset = static_cast<uint32>(bitPosition_ % NetBitsPerByte);
        if (offset + bitCount <= WordBits &&
            bitCapacity_ / NetBitsPerByte - byte >= sizeof(uint64)) {
            StoreLittleEndian<uint64>(data_ + byte, data_[byte] | value << offset);
        } else {
            PutBits(bitPosition_, value, bitCount);
        }

        bitPosition_ += bitCount;
    }

    // 빈(0인) 자리에 value를 넣는다. 범위와 상위 bit는 호출자가 검사했다.
    void PutBits(usize position, uint64 value, uint32 bitCount) noexcept {
        while (bitCount != 0) {
            const uint32 offset = static_cast<uint32>(position % NetBitsPerByte);
            const uint32 room = NetBitsPerByte - offset;
            const uint32 count = bitCount < room ? bitCount : room;
            data_[position / NetBitsPerByte] = static_cast<uint8>(
                data_[position / NetBitsPerByte] | ((value & NetLowBitMask(count)) << offset));
            value >>= count;
            position += count;
            bitCount -= count;
        }
    }

    void ClearBits(usize begin, usize end) noexcept;

    uint8* data_;
    usize bitCapacity_;
    usize bitPosition_ = 0;
    bool overflowed_ = false;
};

} // namespace rocks::net
