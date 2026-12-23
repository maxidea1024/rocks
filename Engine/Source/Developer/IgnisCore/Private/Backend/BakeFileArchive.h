#pragma once

#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Platform/Memory.h>
#include <Serialization/Archive.h>

// 굽기 결과 파일(.rigu·.rigr)이 함께 쓰는 쓰기·읽기 상태다.
namespace rocks::ignis {

inline ArchiveLimits UnboundedBakeFileLimits() noexcept {
    ArchiveLimits limits;
    limits.maxTotalBytes = NumericLimits<usize>::Max();
    limits.maxValueBytes = NumericLimits<usize>::Max();
    limits.maxOperations = NumericLimits<uint64>::Max();
    limits.maxWork = NumericLimits<uint64>::Max();
    return limits;
}

// 처음 오류를 기억하는 쓰기다. 끝에서 한 번만 검사한다.
class BakeFileWriter {
public:
    explicit BakeFileWriter(Allocator& allocator) noexcept
        : writer_(allocator, UnboundedBakeFileLimits()) {
    }

    Result<void> Reserve(usize bytes) noexcept {
        return writer_.Reserve(bytes);
    }

    void U16(uint16 value) noexcept {
        // 낮은 byte가 먼저다.
        constexpr uint32 ByteBits = 8;
        const uint8 bytes[] = {static_cast<uint8>(value), static_cast<uint8>(value >> ByteBits)};
        Raw(Span<const uint8>(bytes));
    }

    void U32(uint32 value) noexcept {
        Record(writer_.WriteU32(value));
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

    void Vector(const Vec3& value) noexcept {
        F32(value.x);
        F32(value.y);
        F32(value.z);
    }

    void Raw(Span<const uint8> bytes) noexcept {
        Record(writer_.WriteRaw(bytes));
    }

    void Hash(const ContentHash& hash) noexcept {
        Raw(Span<const uint8>(hash.bytes, ContentHash::Bytes));
    }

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

// 처음 오류를 기억하는 읽기다. 실패한 뒤의 값은 0이고, 끝에서 한 번만 검사한다.
class BakeFileReader {
public:
    explicit BakeFileReader(Span<const uint8> bytes) noexcept
        : reader_(ArchiveReader::Create(bytes, UnboundedBakeFileLimits())), failed_(!reader_) {
    }

    uint16 U16() noexcept {
        constexpr uint32 ByteBits = 8;
        const Span<const uint8> bytes = Raw(sizeof(uint16));
        return bytes.IsEmpty() ? uint16{0} : static_cast<uint16>(bytes[0] | (bytes[1] << ByteBits));
    }

    uint32 U32() noexcept {
        return Take(&ArchiveReader::ReadU32);
    }

    uint64 U64() noexcept {
        return Take(&ArchiveReader::ReadU64);
    }

    float F32() noexcept {
        return Take(&ArchiveReader::ReadF32);
    }

    double F64() noexcept {
        return Take(&ArchiveReader::ReadF64);
    }

    Vec3 Vector() noexcept {
        const float x = F32();
        const float y = F32();
        const float z = F32();
        return Vec3(x, y, z);
    }

    ContentHash Hash() noexcept {
        ContentHash hash;
        const Span<const uint8> source = Raw(ContentHash::Bytes);
        if (!source.IsEmpty()) {
            platform::MemoryCopy(hash.bytes, source.Data(), source.Size());
        }

        return hash;
    }

    // 다음 count byte다. 모자라면 빈 범위다.
    Span<const uint8> Raw(usize count) noexcept {
        if (failed_) {
            return {};
        }

        auto read = reader_.Value().ReadRaw(count);
        failed_ = !read;
        return failed_ ? Span<const uint8>() : read.Value();
    }

    bool Failed() const noexcept {
        return failed_;
    }

    bool AtEnd() const noexcept {
        return !failed_ && reader_.Value().AtEnd();
    }

private:
    template <typename T>
    T Take(Result<T> (ArchiveReader::*read)() noexcept) noexcept {
        if (failed_) {
            return T();
        }

        auto value = (reader_.Value().*read)();
        failed_ = !value;
        return failed_ ? T() : value.Value();
    }

    Result<ArchiveReader> reader_;
    bool failed_;
};

} // namespace rocks::ignis
