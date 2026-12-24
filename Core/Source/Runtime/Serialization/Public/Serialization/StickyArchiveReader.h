#pragma once

#include <Base/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Platform/Memory.h>
#include <Serialization/Archive.h>
#include <Serialization/StickyArchiveWriter.h>

namespace rocks {

// 처음 실패를 기억하는 ArchiveReader다. 실패한 뒤의 값은 0이고, 끝에서 한 번만 검사한다. 읽은
// 개수로 메모리를 잡기 전에는 Fits로 남은 byte와 견준다.
//
// 사용 예:
//   StickyArchiveReader reader(bytes);
//   const uint32 count = reader.U32();
//   if (!reader.Fits(count, EntryBytes)) { /* 손상 */ }
//   ...
//   if (!reader.AtEnd()) { /* 잘렸거나 남은 byte가 있다 */ }
class StickyArchiveReader {
public:
    explicit StickyArchiveReader(Span<const uint8> bytes,
                                 ArchiveLimits limits = UnboundedArchiveLimits()) noexcept
        : reader_(ArchiveReader::Create(bytes, limits)), failed_(!reader_) {
    }

    uint8 U8() noexcept {
        return Take(&ArchiveReader::ReadU8);
    }

    uint32 U32() noexcept {
        return Take(&ArchiveReader::ReadU32);
    }

    int32 I32() noexcept {
        return static_cast<int32>(U32());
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

    Guid Id() noexcept {
        return Take(&ArchiveReader::ReadGuid);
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

    // 원소 하나가 적어도 elementBytes(0보다 큰 값)인 원소 count개가 남은 byte에 들 수 있는지다.
    // 실패한 뒤에는 거짓이다.
    bool Fits(uint64 count, usize elementBytes) const noexcept {
        return !failed_ && count <= reader_.Value().Remaining() / elementBytes;
    }

    bool Failed() const noexcept {
        return failed_;
    }

    // 실패 없이 모두 읽었는지다.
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

} // namespace rocks
