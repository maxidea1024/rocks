#include <SaveGame/SaveFile.h>

#include <Compression/Compression.h>
#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Hash/Crc32.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

constexpr uint8 SaveFileMagic[4] = {'R', 'S', 'A', 'V'};
constexpr uint32 SaveFlagCompressed = 1;
constexpr usize SaveHeaderCrcBytes = 4;
// 어느 버전이든 같은 앞부분(magic, 버전, 헤더 byte 수)이다.
constexpr usize SaveHeaderPreambleBytes = 8;
// 슬롯 표기의 글자를 뺀 헤더 크기다.
constexpr usize SaveHeaderFixedBytes = 97;

static_assert(SaveHeaderFixedBytes + MaxSaveSlotNameBytes <= MaxSaveFileHeaderBytes);

Result<SaveFileHeader> CorruptHeader() noexcept {
    return Result<SaveFileHeader>::Failure(ErrorCode::CorruptData);
}

Guid ReadGuid(ByteReader& reader) noexcept {
    // GuidBytes와 같은 순서다(글자로 쓴 순서).
    Guid value;
    value.high = reader.ReadU64BE();
    value.low = reader.ReadU64BE();
    return value;
}

} // namespace

Result<void> EncodeSaveFile(const SaveSlotKey& slot, const SaveDescription& description,
                            Span<const uint8> content, Array<uint8>& file) noexcept {
    file.Clear();
    if (content.Size() > MaxSaveContentBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const usize headerBytes = SaveHeaderFixedBytes + slot.Name().ByteCount();
    auto fail = [&](ErrorCode error) noexcept {
        file.Clear();
        return Result<void>::Failure(error);
    };
    if (auto sized = file.TryResize(headerBytes); !sized) {
        return fail(sized.Error());
    }

    bool compressed = false;
    if (content.Size() >= MinCompressedSaveBytes) {
        const auto settings = CompressionSettings::TryDefault(CompressionFormat::Zstd);
        if (!settings) {
            return fail(settings.Error());
        }

        const auto packed = TryCompressAppend(settings.Value(), content, file);
        if (!packed) {
            return fail(packed.Error());
        }

        compressed = packed.Value() < content.Size();
    }

    if (!compressed) {
        if (auto sized = file.TryResize(headerBytes); !sized) {
            return fail(sized.Error());
        }

        if (auto appended = file.TryAppend(content); !appended) {
            return fail(appended.Error());
        }
    }

    const Span<const uint8> stored(file.Data() + headerBytes, file.Size() - headerBytes);
    const ContentHash hash = ContentHasher::Hash(stored);
    Array<uint8> header(file.GetAllocator());
    if (auto reserved = header.TryReserve(headerBytes); !reserved) {
        return fail(reserved.Error());
    }

    ByteWriter writer(header);
    writer.WriteBytes(Span<const uint8>(SaveFileMagic, sizeof(SaveFileMagic)));
    writer.WriteU16LE(SaveFileVersion);
    writer.WriteU16LE(static_cast<uint16>(headerBytes));
    writer.WriteU32LE(static_cast<uint32>(description.kind));
    writer.WriteU32LE(compressed ? SaveFlagCompressed : 0u);
    writer.WriteU64LE(static_cast<uint64>(description.savedAt.Ticks()));
    writer.WriteU32LE(description.dataVersion);
    writer.WriteBytes(GuidBytes(description.classId).View());
    writer.WriteU64LE(content.Size());
    writer.WriteU64LE(stored.Size());
    writer.WriteBytes(Span<const uint8>(hash.bytes, ContentHash::Bytes));
    writer.WriteU8(static_cast<uint8>(slot.Name().ByteCount()));
    writer.WriteBytes(Span<const uint8>(reinterpret_cast<const uint8*>(slot.Name().Data()),
                                        slot.Name().ByteCount()));
    writer.WriteU32LE(Crc32(header.View()));
    if (auto status = writer.Status(); !status) {
        return fail(status.Error());
    }

    platform::MemoryCopy(file.Data(), header.Data(), headerBytes);
    return Result<void>::Success();
}

Result<SaveFileHeader> ReadSaveFileHeader(Span<const uint8> prefix, uint64 fileBytes) noexcept {
    if (fileBytes > MaxSaveFileBytes || prefix.Size() > fileBytes) {
        return CorruptHeader();
    }

    ByteReader reader(prefix);
    const Span<const uint8> magic = reader.Take(sizeof(SaveFileMagic));
    const uint16 version = reader.ReadU16LE();
    const usize headerBytes = reader.ReadU16LE();
    if (reader.Failed() ||
        platform::MemoryCompare(magic.Data(), SaveFileMagic, sizeof(SaveFileMagic)) != 0 ||
        headerBytes < SaveHeaderPreambleBytes + SaveHeaderCrcBytes ||
        headerBytes > MaxSaveFileHeaderBytes || headerBytes > prefix.Size()) {
        return CorruptHeader();
    }

    // CRC는 어느 버전이든 헤더의 끝 4 byte다. 그래서 버전 숫자가 깨진 파일을 새 형식으로 오해하지
    // 않는다.
    const usize checkedBytes = headerBytes - SaveHeaderCrcBytes;
    ByteReader checksum(Span<const uint8>(prefix.Data() + checkedBytes, SaveHeaderCrcBytes));
    if (Crc32(Span<const uint8>(prefix.Data(), checkedBytes)) != checksum.ReadU32LE() ||
        version == 0) {
        return CorruptHeader();
    }

    if (version > SaveFileVersion) {
        return Result<SaveFileHeader>::Failure(ErrorCode::Unsupported);
    }

    SaveFileHeader header;
    ByteReader fields(Span<const uint8>(prefix.Data(), checkedBytes));
    (void)fields.Skip(SaveHeaderPreambleBytes);
    const uint32 kind = fields.ReadU32LE();
    const uint32 flags = fields.ReadU32LE();
    const int64 savedAt = static_cast<int64>(fields.ReadU64LE());
    header.description.dataVersion = fields.ReadU32LE();
    header.description.classId = ReadGuid(fields);
    header.contentBytes = fields.ReadU64LE();
    header.storedBytes = fields.ReadU64LE();
    const Span<const uint8> hash = fields.Take(ContentHash::Bytes);
    const Span<const uint8> name = fields.Take(fields.ReadU8());
    if (fields.Failed() || fields.Remaining() != 0) {
        return CorruptHeader();
    }

    const auto time = DateTime::TryFromTicks(savedAt);
    const auto slot = SaveSlotKey::TryMake(
        SaveSlot{StringView(reinterpret_cast<const char*>(name.Data()), name.Size())});
    if ((kind != static_cast<uint32>(SaveContentKind::Object) &&
         kind != static_cast<uint32>(SaveContentKind::WorldState)) ||
        (flags & ~SaveFlagCompressed) != 0 || !time || !slot) {
        return CorruptHeader();
    }

    header.compressed = (flags & SaveFlagCompressed) != 0;
    // 압축은 줄었을 때만 하므로 압축한 내용은 늘 원본보다 작다.
    if (header.contentBytes > MaxSaveContentBytes ||
        header.storedBytes != fileBytes - headerBytes ||
        (header.compressed ? header.storedBytes >= header.contentBytes
                           : header.storedBytes != header.contentBytes)) {
        return CorruptHeader();
    }

    header.description.kind = static_cast<SaveContentKind>(kind);
    header.description.savedAt = time.Value();
    header.headerBytes = static_cast<uint32>(headerBytes);
    platform::MemoryCopy(header.storedHash.bytes, hash.Data(), ContentHash::Bytes);
    platform::MemoryCopy(header.slotNameText, name.Data(), name.Size());
    header.slotNameBytes = static_cast<uint8>(name.Size());
    return Result<SaveFileHeader>::Success(header);
}

Result<SaveFileHeader> CheckSaveFile(Span<const uint8> file) noexcept {
    const usize prefixBytes =
        file.Size() < MaxSaveFileHeaderBytes ? file.Size() : MaxSaveFileHeaderBytes;
    auto header = ReadSaveFileHeader(Span<const uint8>(file.Data(), prefixBytes), file.Size());
    if (!header) {
        return header;
    }

    const usize headerBytes = header.Value().headerBytes;
    const Span<const uint8> stored(file.Data() + headerBytes, file.Size() - headerBytes);
    if (ContentHasher::Hash(stored) != header.Value().storedHash) {
        return CorruptHeader();
    }

    return header;
}

Result<SaveFileHeader> DecodeSaveFile(Span<const uint8> file, Array<uint8>& content) noexcept {
    content.Clear();
    auto header = CheckSaveFile(file);
    if (!header) {
        return header;
    }

    const usize headerBytes = header.Value().headerBytes;
    const Span<const uint8> stored(file.Data() + headerBytes, file.Size() - headerBytes);
    if (!header.Value().compressed) {
        if (auto appended = content.TryAppend(stored); !appended) {
            return Result<SaveFileHeader>::Failure(appended.Error());
        }

        return header;
    }

    const usize contentBytes = static_cast<usize>(header.Value().contentBytes);
    if (auto sized = content.TryResize(contentBytes); !sized) {
        return Result<SaveFileHeader>::Failure(sized.Error());
    }

    const auto unpacked =
        TryDecompress(CompressionFormat::Zstd, stored, Span<uint8>(content.Data(), contentBytes),
                      content.GetAllocator());
    if (unpacked && unpacked.Value() == contentBytes) {
        return header;
    }

    content.Clear();
    if (!unpacked && unpacked.Error() == ErrorCode::OutOfMemory) {
        return Result<SaveFileHeader>::Failure(ErrorCode::OutOfMemory);
    }

    return CorruptHeader();
}

} // namespace rocks
