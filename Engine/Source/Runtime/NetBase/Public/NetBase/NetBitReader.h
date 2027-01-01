#pragma once

#include <Base/Endian.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <NetBase/NetBits.h>
#include <Platform/Memory.h>

namespace rocks::net {

// NetBitWriter가 쓴 bit를 읽는 범위 검사 cursor다(Docs/Design/GameNetworking 2.8절). 상대가 보낸
// byte는 모두 적대적 입력으로 다룬다: 어떤 입력에도 assert·Fatal을 내지 않는다.
//
// 실패는 이어진다. 남은 bit보다 많이 읽거나 범위 밖 값을 만나면 HasFailed가 참이 되고, 그 읽기와 그
// 뒤의 모든 읽기는 0(빈 범위)을 돌려준다. 그래서 여러 필드를 이어 읽고 한 번만 확인한다. 값은
// 실패를 확인한 뒤에만 쓴다:
//   NetBitReader reader(payload);
//   const uint32 slot = static_cast<uint32>(reader.ReadBounded(MaxSlot));
//   const bool visible = reader.ReadBool();
//   if (reader.HasFailed()) {
//       return ReportViolation();      // 패킷을 버린다
//   }
// 반복 횟수를 읽은 값으로 정할 때는 개수의 상한을 ReadBounded로 먼저 막고 반복 안에서 HasFailed를
// 본다.
//
// 수명: 바이트 범위를 빌린다. 할당하지 않는다. 복사하면 같은 원본의 독립 cursor다.
class ROCKS_NETBASE_API NetBitReader {
public:
    constexpr NetBitReader() noexcept = default;

    explicit NetBitReader(Span<const uint8> bytes) noexcept
        : data_(bytes.Data()), bitCount_(bytes.Size() * NetBitsPerByte) {
    }

    bool HasFailed() const noexcept {
        return failed_;
    }

    // 값의 뜻이 틀린 경우(모르는 종류, 금지된 조합)를 읽기 실패와 같은 상태로 만든다.
    void MarkFailed() noexcept {
        failed_ = true;
    }

    // 다음에 읽을 bit 위치다. 실패한 뒤에는 마지막 성공 위치에 머문다(진단용).
    usize BitPosition() const noexcept {
        return bitPosition_;
    }

    // 남은 bit 수다. 실패했으면 0이다.
    usize RemainingBits() const noexcept {
        return failed_ ? 0 : bitCount_ - bitPosition_;
    }

    // bitCount bit를 읽는다. bitCount는 0–64다(넘으면 실패).
    uint64 ReadBits(uint32 bitCount) noexcept {
        if (failed_ || bitCount > NetMaxFieldBits || bitCount > bitCount_ - bitPosition_) {
            failed_ = true;
            return 0;
        }

        const usize byte = bitPosition_ / NetBitsPerByte;
        const uint32 shift = static_cast<uint32>(bitPosition_ % NetBitsPerByte);
        if (shift + bitCount <= sizeof(uint64) * NetBitsPerByte &&
            bitCount_ / NetBitsPerByte - byte >= sizeof(uint64)) {
            bitPosition_ += bitCount;
            return (LoadLittleEndian<uint64>(data_ + byte) >> shift) & NetLowBitMask(bitCount);
        }

        uint64 value = 0;
        uint32 filled = 0;
        while (filled < bitCount) {
            const uint32 offset = static_cast<uint32>(bitPosition_ % NetBitsPerByte);
            const uint32 room = NetBitsPerByte - offset;
            const uint32 wanted = bitCount - filled;
            const uint32 count = wanted < room ? wanted : room;
            const uint64 bits =
                (uint64{data_[bitPosition_ / NetBitsPerByte]} >> offset) & NetLowBitMask(count);
            value |= bits << filled;
            filled += count;
            bitPosition_ += count;
        }

        return value;
    }

    bool ReadBool() noexcept {
        return ReadBits(1) != 0;
    }

    // WriteBounded(value, maximum)의 짝이다. 읽은 값이 maximum보다 크면 실패다(범위에 필요한 bit
    // 수는 maximum보다 큰 값도 담을 수 있다).
    uint64 ReadBounded(uint64 maximum) noexcept {
        const usize start = bitPosition_;
        const uint64 value = ReadBits(NetBitsForRange(maximum));
        if (value > maximum) {
            bitPosition_ = start;
            failed_ = true;
            return 0;
        }

        return value;
    }

    // WriteVarUInt의 짝이다. 64 bit를 넘는 값과, 끝에 0인 묶음이 붙은 값(같은 수의 다른 표기)은
    // 실패다.
    uint64 ReadVarUInt() noexcept;

    int64 ReadVarInt() noexcept {
        const uint64 bits = ReadVarUInt();
        return static_cast<int64>((bits >> 1) ^
                                  ((bits & 1) != 0 ? NumericLimits<uint64>::Max() : 0));
    }

    // bit 표현 그대로다. NaN·무한대도 나올 수 있으므로 게임 값으로 쓰기 전에 유한한지 검사한다.
    float ReadFloat() noexcept {
        return platform::BitCast<float>(
            static_cast<uint32>(ReadBits(sizeof(uint32) * NetBitsPerByte)));
    }

    double ReadDouble() noexcept {
        return platform::BitCast<double>(ReadBits(sizeof(uint64) * NetBitsPerByte));
    }

    // target을 모두 채운다. 남은 것이 모자라면 실패이고 target은 0으로 채운다.
    void ReadBytes(Span<uint8> target) noexcept;

    // byte 경계에서 count byte를 복사 없이 빌린다(긴 본문). 경계가 아니거나 모자라면 실패이고 빈
    // 범위다. 결과의 수명은 원본과 같다.
    Span<const uint8> TakeBytes(usize count) noexcept;

    // 다음 byte 경계로 건너뛴다. 건너뛰는 bit가 0이 아니면 실패다(쓰는 쪽은 언제나 0을 채운다).
    void AlignToByte() noexcept;

    // bitCount bit를 읽지 않고 넘긴다(쓰지 않기로 한 내용). 모자라면 실패다.
    void SkipBits(usize bitCount) noexcept {
        if (failed_ || bitCount > bitCount_ - bitPosition_) {
            failed_ = true;
            return;
        }

        bitPosition_ += bitCount;
    }

private:
    const uint8* data_ = nullptr;
    usize bitCount_ = 0;
    usize bitPosition_ = 0;
    bool failed_ = false;
};

} // namespace rocks::net
