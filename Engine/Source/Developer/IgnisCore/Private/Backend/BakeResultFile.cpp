#include <IgnisCore/Backend/BakeResultFile.h>

#include <ContentHashing/ContentHasher.h>

#include "BakeFileArchive.h"

namespace rocks::ignis {

namespace BakeResultFile_cpp {

// 할당 하나가 파일에서 차지하는 크기다.
constexpr usize TotalsBytes = 3 * sizeof(uint64);

} // namespace BakeResultFile_cpp

ContentHash HashBakeUnits(Span<const ContentHash> units) noexcept {
    ContentHasher hasher;
    for (const ContentHash& unit : units) {
        hasher.Update(Span<const uint8>(unit.bytes, ContentHash::Bytes));
    }

    return hasher.Finish();
}

Result<void> WriteBakeResultFile(const BakeResultFile& result, Array<uint8>& out) noexcept {
    if (result.allocations.Size() > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    BakeFileWriter writer(out.GetAllocator());
    writer.Raw(Span<const uint8>(BakeResultFileMagic));
    writer.U32(BakeResultFileFormatVersion);
    writer.Hash(result.sceneRevision);
    writer.U32(result.unitCount);
    writer.Hash(result.checksum);
    writer.U32(static_cast<uint32>(result.allocations.Size()));
    for (const BakeSampleTotals& totals : result.allocations) {
        writer.U64(totals.finishedSamples);
        writer.U64(totals.rejectedSamples);
        writer.U64(totals.overflowRays);
    }

    writer.Hash(ContentHasher::Hash(writer.View()));
    if (writer.Error() != ErrorCode::None) {
        return Result<void>::Failure(writer.Error());
    }

    out = writer.TakeBytes();
    return Result<void>::Success();
}

Result<BakeResultFile> ReadBakeResultFile(Span<const uint8> bytes, Allocator& allocator) noexcept {
    BakeFileReader reader(bytes);
    const Span<const uint8> magic = reader.Raw(sizeof(BakeResultFileMagic));
    const uint32 version = reader.U32();
    if (reader.Failed() || platform::MemoryCompare(magic.Data(), BakeResultFileMagic,
                                                   sizeof(BakeResultFileMagic)) != 0) {
        return Result<BakeResultFile>::Failure(ErrorCode::CorruptData);
    }

    if (version != BakeResultFileFormatVersion) {
        return Result<BakeResultFile>::Failure(ErrorCode::Unsupported);
    }

    BakeResultFile out(allocator);
    out.sceneRevision = reader.Hash();
    out.unitCount = reader.U32();
    out.checksum = reader.Hash();
    const uint32 count = reader.U32();
    // 손상된 개수로 큰 메모리를 잡지 않게 남은 크기와 먼저 맞춘다.
    if (reader.Failed() || count > bytes.Size() / BakeResultFile_cpp::TotalsBytes) {
        return Result<BakeResultFile>::Failure(ErrorCode::CorruptData);
    }

    if (!out.allocations.TryResize(count)) {
        return Result<BakeResultFile>::Failure(ErrorCode::OutOfMemory);
    }

    for (BakeSampleTotals& totals : out.allocations) {
        totals.finishedSamples = reader.U64();
        totals.rejectedSamples = reader.U64();
        totals.overflowRays = reader.U64();
    }

    const ContentHash hash = reader.Hash();
    if (!reader.AtEnd() ||
        ContentHasher::Hash(bytes.Slice(0, bytes.Size() - ContentHash::Bytes)) != hash) {
        return Result<BakeResultFile>::Failure(ErrorCode::CorruptData);
    }

    return Result<BakeResultFile>::Success(static_cast<BakeResultFile&&>(out));
}

} // namespace rocks::ignis
