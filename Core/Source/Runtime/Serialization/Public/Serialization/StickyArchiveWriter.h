#pragma once

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Serialization/Archive.h>

namespace rocks {

// 엔진이 만든 큰 이진 자료(굽기 결과 등)의 한도다. 크기는 부르는 쪽이 이미 정했으므로 막지 않는다.
// 밖에서 온 입력에는 쓰지 않는다.
inline ArchiveLimits UnboundedArchiveLimits() noexcept {
    ArchiveLimits limits;
    limits.maxTotalBytes = NumericLimits<usize>::Max();
    limits.maxValueBytes = NumericLimits<usize>::Max();
    limits.maxOperations = NumericLimits<uint64>::Max();
    limits.maxWork = NumericLimits<uint64>::Max();
    return limits;
}

// 처음 오류를 기억하는 ArchiveWriter다. 값마다 결과를 보지 않고 끝에서 한 번만 검사한다. 실패한
// 뒤의 쓰기도 이어지지만 결과는 버려야 한다.
//
// 사용 예:
//   StickyArchiveWriter writer(allocator);
//   writer.U32(Magic);
//   writer.F32(value);
//   if (writer.Error() != ErrorCode::None) {
//       return Result<Array<uint8>>::Failure(writer.Error());
//   }
//
//   return Result<Array<uint8>>::Success(writer.TakeBytes());
class StickyArchiveWriter {
public:
    explicit StickyArchiveWriter(Allocator& allocator,
                                 ArchiveLimits limits = UnboundedArchiveLimits()) noexcept
        : writer_(allocator, limits) {
    }

    // 다시 할당하지 않게 용량을 미리 잡는다. 오류: ArchiveWriter::Reserve와 같다(기억하지 않는다).
    Result<void> Reserve(usize bytes) noexcept {
        return writer_.Reserve(bytes);
    }

    void U8(uint8 value) noexcept {
        Record(writer_.WriteU8(value));
    }

    void U32(uint32 value) noexcept {
        Record(writer_.WriteU32(value));
    }

    // two's-complement다.
    void I32(int32 value) noexcept {
        U32(static_cast<uint32>(value));
    }

    void U64(uint64 value) noexcept {
        Record(writer_.WriteU64(value));
    }

    void F32(float value) noexcept {
        Record(writer_.WriteF32(value));
    }

    void F64(double value) noexcept {
        Record(writer_.WriteF64(value));
    }

    void Id(const Guid& value) noexcept {
        Record(writer_.WriteGuid(value));
    }

    void Raw(Span<const uint8> bytes) noexcept {
        Record(writer_.WriteRaw(bytes));
    }

    void Hash(const ContentHash& hash) noexcept {
        Raw(Span<const uint8>(hash.bytes, ContentHash::Bytes));
    }

    // 처음 실패한 쓰기의 오류다. 없으면 None이다.
    ErrorCode Error() const noexcept {
        return error_;
    }

    Span<const uint8> View() const noexcept {
        return writer_.View();
    }

    Array<uint8> TakeBytes() noexcept {
        return writer_.TakeBytes();
    }

private:
    void Record(const Result<void>& written) noexcept {
        if (!written && error_ == ErrorCode::None) {
            error_ = written.Error();
        }
    }

    ArchiveWriter writer_;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks
