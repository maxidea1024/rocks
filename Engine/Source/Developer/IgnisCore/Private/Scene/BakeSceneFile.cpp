#include <Compression/Compression.h>
#include <ContentHashing/ContentHasher.h>
#include <Base/NumericLimits.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
#include <Serialization/Archive.h>
#include <string.h>
#include "BakeSceneChunkCodec.h"

// BakeScene 파일 조립(Docs/Design/Ignis 14.8.3절 "파일"): chunk 원래 byte → 해시·revision → zstd →
// 헤더·테이블·몸.
namespace rocks {

namespace {

namespace bake_scene_file {

// 원래 byte를 모두 이은 버퍼와 chunk마다의 끝 위치다.
struct EncodedChunks {
    explicit EncodedChunks(Allocator& allocator) noexcept : bytes(allocator) {
    }

    Array<uint8> bytes;
    usize ends[BakeSceneChunkCount] = {};

    Span<const uint8> Chunk(uint32 index) const noexcept {
        const usize begin = index == 0 ? 0 : ends[index - 1];
        return bytes.View().Slice(begin, ends[index] - begin);
    }
};

ArchiveLimits UnboundedLimits() noexcept {
    ArchiveLimits limits;
    limits.maxTotalBytes = NumericLimits<usize>::Max();
    limits.maxValueBytes = NumericLimits<usize>::Max();
    limits.maxOperations = NumericLimits<uint64>::Max();
    limits.maxWork = NumericLimits<uint64>::Max();
    return limits;
}

BakeSceneChunk KindAt(uint32 index) noexcept {
    return static_cast<BakeSceneChunk>(index + 1);
}

Result<void> Encode(const BakeScene& scene, EncodedChunks& out) noexcept {
    if (auto valid = ValidateBakeScene(scene); !valid) {
        return valid;
    }

    ArchiveWriter writer(out.bytes.GetAllocator(), UnboundedLimits());
    for (uint32 index = 0; index < BakeSceneChunkCount; ++index) {
        const usize begin = writer.ByteCount();
        if (auto encoded = bake_scene_codec::EncodeChunk(scene, KindAt(index), writer); !encoded) {
            return encoded;
        }

        if (writer.ByteCount() - begin > BakeSceneMaxChunkBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        out.ends[index] = writer.ByteCount();
    }

    out.bytes = writer.TakeBytes();
    return Result<void>::Success();
}

void PutU32(uint8* out, uint32 value) noexcept {
    for (usize index = 0; index < 4; ++index) {
        out[index] = static_cast<uint8>(value >> (8 * index));
    }
}

void PutU64(uint8* out, uint64 value) noexcept {
    for (usize index = 0; index < 8; ++index) {
        out[index] = static_cast<uint8>(value >> (8 * index));
    }
}

uint32 GetU32(const uint8* in) noexcept {
    uint32 value = 0;
    for (usize index = 0; index < 4; ++index) {
        value |= static_cast<uint32>(in[index]) << (8 * index);
    }

    return value;
}

uint64 GetU64(const uint8* in) noexcept {
    uint64 value = 0;
    for (usize index = 0; index < 8; ++index) {
        value |= static_cast<uint64>(in[index]) << (8 * index);
    }

    return value;
}

// revision 입력에 chunk 하나(종류 u32, 원래 크기 u64, 원래 byte)를 더한다.
void HashChunk(ContentHasher& hasher, uint32 kind, Span<const uint8> bytes) noexcept {
    uint8 prefix[12];
    PutU32(prefix, kind);
    PutU64(prefix + 4, bytes.Size());
    hasher.Update(Span<const uint8>(prefix, sizeof(prefix)));
    hasher.Update(bytes);
}

ContentHash Revision(const EncodedChunks& chunks) noexcept {
    ContentHasher hasher;
    for (uint32 index = 0; index < BakeSceneChunkCount; ++index) {
        HashChunk(hasher, static_cast<uint32>(KindAt(index)), chunks.Chunk(index));
    }

    return hasher.Finish();
}

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 형식·크기 검사를 통과한 헤더다.
struct Header {
    ContentHash revision;
};

Result<Header> ReadHeader(Span<const uint8> bytes) noexcept {
    constexpr usize TableEnd =
        BakeSceneHeaderBytes + BakeSceneChunkCount * BakeSceneChunkEntryBytes;
    if (bytes.Size() < TableEnd || memcmp(bytes.Data(), BakeSceneMagic, 4) != 0 ||
        GetU32(bytes.Data() + 4) != BakeSceneFormatVersion ||
        GetU32(bytes.Data() + 40) != BakeSceneChunkCount) {
        return Result<Header>::Failure(ErrorCode::CorruptData);
    }

    Header header;
    memcpy(header.revision.bytes, bytes.Data() + 8, ContentHash::Bytes);
    return Result<Header>::Success(header);
}

} // namespace bake_scene_file

} // namespace

Result<ContentHash> BakeSceneRevision(const BakeScene& scene) noexcept {
    bake_scene_file::EncodedChunks chunks(scene.GetAllocator());
    if (auto encoded = bake_scene_file::Encode(scene, chunks); !encoded) {
        return Result<ContentHash>::Failure(encoded.Error());
    }

    return Result<ContentHash>::Success(bake_scene_file::Revision(chunks));
}

Result<void> WriteBakeScene(const BakeScene& scene, Array<uint8>& out,
                            int32 compressionLevel) noexcept {
    auto settings = CompressionSettings::TryMake(CompressionFormat::Zstd, compressionLevel);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    Allocator& allocator = out.GetAllocator();
    bake_scene_file::EncodedChunks chunks(allocator);
    if (auto encoded = bake_scene_file::Encode(scene, chunks); !encoded) {
        return encoded;
    }

    // 헤더·테이블 자리를 먼저 잡고 몸을 뒤에 붙인 다음 테이블을 채운다.
    constexpr usize TableEnd =
        BakeSceneHeaderBytes + BakeSceneChunkCount * BakeSceneChunkEntryBytes;
    Array<uint8> file(allocator);
    if (auto sized = file.TryResize(TableEnd); !sized) {
        return sized;
    }

    uint64 compressedSizes[BakeSceneChunkCount] = {};
    for (uint32 index = 0; index < BakeSceneChunkCount; ++index) {
        auto compressed = TryCompressAppend(settings.Value(), chunks.Chunk(index), file);
        if (!compressed) {
            return Result<void>::Failure(compressed.Error());
        }

        compressedSizes[index] = compressed.Value();
    }

    uint8* header = file.Data();
    memcpy(header, BakeSceneMagic, 4);
    bake_scene_file::PutU32(header + 4, BakeSceneFormatVersion);
    const ContentHash revision = bake_scene_file::Revision(chunks);
    memcpy(header + 8, revision.bytes, ContentHash::Bytes);
    bake_scene_file::PutU32(header + 40, BakeSceneChunkCount);
    uint64 offset = TableEnd;
    for (uint32 index = 0; index < BakeSceneChunkCount; ++index) {
        const Span<const uint8> original = chunks.Chunk(index);
        uint8* entry = header + BakeSceneHeaderBytes + index * BakeSceneChunkEntryBytes;
        bake_scene_file::PutU32(entry, static_cast<uint32>(bake_scene_file::KindAt(index)));
        bake_scene_file::PutU64(entry + 4, offset);
        bake_scene_file::PutU64(entry + 12, compressedSizes[index]);
        bake_scene_file::PutU64(entry + 20, original.Size());
        const ContentHash hash = ContentHasher::Hash(original);
        memcpy(entry + 28, hash.bytes, ContentHash::Bytes);
        offset += compressedSizes[index];
    }

    out = Move(file);
    return Result<void>::Success();
}

Result<ContentHash> ReadBakeSceneRevision(Span<const uint8> bytes) noexcept {
    auto header = bake_scene_file::ReadHeader(bytes);
    if (!header) {
        return Result<ContentHash>::Failure(header.Error());
    }

    return Result<ContentHash>::Success(header.Value().revision);
}

Result<void> ReadBakeScene(Span<const uint8> bytes, BakeScene& out,
                           platform::Atomic<uint64>* workCounter) noexcept {
    const auto countWork = [workCounter]() noexcept {
        if (workCounter != nullptr) {
            (void)workCounter->FetchAdd<platform::MemoryOrder::Relaxed>(1);
        }
    };
    Allocator& allocator = out.GetAllocator();
    out = BakeScene(allocator);
    auto header = bake_scene_file::ReadHeader(bytes);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    BakeScene scene(allocator);
    ContentHasher revision;
    Array<uint8> original(allocator);
    uint64 expectedOffset = BakeSceneHeaderBytes + BakeSceneChunkCount * BakeSceneChunkEntryBytes;
    for (uint32 index = 0; index < BakeSceneChunkCount; ++index) {
        const uint8* entry = bytes.Data() + BakeSceneHeaderBytes + index * BakeSceneChunkEntryBytes;
        const uint32 kind = bake_scene_file::GetU32(entry);
        const uint64 offset = bake_scene_file::GetU64(entry + 4);
        const uint64 compressedSize = bake_scene_file::GetU64(entry + 12);
        const uint64 originalSize = bake_scene_file::GetU64(entry + 20);
        // 종류 순서·빈틈 없는 offset·파일 범위를 본다.
        if (kind != static_cast<uint32>(bake_scene_file::KindAt(index)) ||
            offset != expectedOffset || compressedSize == 0 ||
            compressedSize > bytes.Size() - offset || originalSize > BakeSceneMaxChunkBytes) {
            return bake_scene_file::Corrupt();
        }

        expectedOffset = offset + compressedSize;
        if (auto sized = original.TryResize(static_cast<usize>(originalSize)); !sized) {
            return sized;
        }

        const Span<const uint8> packed =
            bytes.Slice(static_cast<usize>(offset), static_cast<usize>(compressedSize));
        auto restored = TryDecompress(CompressionFormat::Zstd, packed,
                                      Span<uint8>(original.Data(), original.Size()), allocator);
        if (!restored) {
            return restored.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(ErrorCode::OutOfMemory)
                       : bake_scene_file::Corrupt();
        }

        countWork();
        const Span<const uint8> chunk = original.View();
        ContentHash hash;
        memcpy(hash.bytes, entry + 28, ContentHash::Bytes);
        if (restored.Value() != originalSize || ContentHasher::Hash(chunk) != hash) {
            return bake_scene_file::Corrupt();
        }

        bake_scene_file::HashChunk(revision, kind, chunk);
        countWork();
        auto reader = ArchiveReader::Create(chunk, bake_scene_file::UnboundedLimits());
        if (!reader) {
            return bake_scene_file::Corrupt();
        }

        if (auto decoded = bake_scene_codec::DecodeChunk(bake_scene_file::KindAt(index),
                                                         reader.Value(), scene);
            !decoded) {
            return decoded;
        }

        countWork();
    }

    if (expectedOffset != bytes.Size() || revision.Finish() != header.Value().revision) {
        return bake_scene_file::Corrupt();
    }

    if (!ValidateBakeScene(scene)) {
        return bake_scene_file::Corrupt();
    }

    out = Move(scene);
    return Result<void>::Success();
}

} // namespace rocks
