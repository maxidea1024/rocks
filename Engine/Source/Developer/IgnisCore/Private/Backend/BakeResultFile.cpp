#include <IgnisCore/Backend/BakeResultFile.h>

#include <ContentHashing/ContentHasher.h>

#include "BakeFileArchive.h"

namespace rocks::ignis {

namespace BakeResultFile_cpp {

// checksum에서 볼륨 해시 앞에 넣는 값이다. 할당이 하나 더 있는 것과 구별한다.
constexpr uint8 VolumeMarker = 1;
// 할당 하나가 파일에서 차지하는 크기다.
constexpr usize AllocationBytes = 3 * sizeof(uint64) + 3 * sizeof(uint32);

void WriteTotals(BakeFileWriter& writer, const BakeSampleTotals& totals) noexcept {
    writer.U64(totals.finishedSamples);
    writer.U64(totals.rejectedSamples);
    writer.U64(totals.overflowRays);
}

BakeSampleTotals ReadTotals(BakeFileReader& reader) noexcept {
    BakeSampleTotals out;
    out.finishedSamples = reader.U64();
    out.rejectedSamples = reader.U64();
    out.overflowRays = reader.U64();
    return out;
}

} // namespace BakeResultFile_cpp

ContentHash HashBakeUnits(Span<const ContentHash> units) noexcept {
    return HashBakeResult(units, {}, {});
}

ContentHash HashBakeResult(Span<const ContentHash> units, Span<const ContentHash> allocations,
                           const Optional<ContentHash>& volume) noexcept {
    // 단위와 할당의 경계가 달라도 해시가 달라지게 단위 수를 먼저 넣는다.
    uint8 count[sizeof(uint64)];
    for (usize index = 0; index < sizeof(count); ++index) {
        count[index] = static_cast<uint8>(uint64{units.Size()} >> (index * 8));
    }

    ContentHasher hasher;
    hasher.Update(Span<const uint8>(count));
    for (const ContentHash& unit : units) {
        hasher.Update(Span<const uint8>(unit.bytes, ContentHash::Bytes));
    }

    for (const ContentHash& allocation : allocations) {
        hasher.Update(Span<const uint8>(allocation.bytes, ContentHash::Bytes));
    }

    if (volume.HasValue()) {
        hasher.Update(Span<const uint8>(&BakeResultFile_cpp::VolumeMarker, 1));
        hasher.Update(Span<const uint8>(volume.Value().bytes, ContentHash::Bytes));
    }

    return hasher.Finish();
}

Result<void> WriteBakeResultFile(const BakeResultFile& result, Array<uint8>& out) noexcept {
    const StringView denoiser = result.denoiser.View();
    if (result.allocations.Size() > NumericLimits<uint32>::Max() ||
        denoiser.ByteCount() > BakeMaxDenoiserIdentityBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    BakeFileWriter writer(out.GetAllocator());
    writer.Raw(Span<const uint8>(BakeResultFileMagic));
    writer.U32(BakeResultFileFormatVersion);
    writer.Hash(result.sceneRevision);
    writer.U32(result.unitCount);
    writer.Hash(result.checksum);
    writer.U32(static_cast<uint32>(result.backend));
    writer.U32(result.backendVersion);
    writer.U32(static_cast<uint32>(denoiser.ByteCount()));
    writer.Raw(
        Span<const uint8>(reinterpret_cast<const uint8*>(denoiser.Data()), denoiser.ByteCount()));
    BakeResultFile_cpp::WriteTotals(writer, result.volumeSamples);
    writer.U32(result.volume.HasValue() ? 1 : 0);
    writer.Hash(result.volume.HasValue() ? result.volume.Value() : ContentHash());
    writer.U32(static_cast<uint32>(result.allocations.Size()));
    for (const BakeAllocationResult& allocation : result.allocations) {
        BakeResultFile_cpp::WriteTotals(writer, allocation.samples);
        writer.U32(allocation.coveredTexels);
        writer.U32(allocation.invalidTexels);
        writer.U32(allocation.layers);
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
    const uint32 backend = reader.U32();
    out.backendVersion = reader.U32();
    const uint32 denoiserBytes = reader.U32();
    if (backend > static_cast<uint32>(BakeBackendKind::Gpu) ||
        denoiserBytes > BakeMaxDenoiserIdentityBytes) {
        return Result<BakeResultFile>::Failure(ErrorCode::CorruptData);
    }

    out.backend = static_cast<BakeBackendKind>(backend);
    const Span<const uint8> denoiser = reader.Raw(denoiserBytes);
    if (auto assigned = out.denoiser.TryAssign(
            StringView(reinterpret_cast<const char*>(denoiser.Data()), denoiser.Size()));
        !assigned) {
        return Result<BakeResultFile>::Failure(assigned.Error());
    }

    out.volumeSamples = BakeResultFile_cpp::ReadTotals(reader);
    const uint32 hasVolume = reader.U32();
    const ContentHash volume = reader.Hash();
    if (hasVolume > 1) {
        return Result<BakeResultFile>::Failure(ErrorCode::CorruptData);
    }

    if (hasVolume != 0) {
        out.volume = volume;
    }

    const uint32 count = reader.U32();
    // 손상된 개수로 큰 메모리를 잡지 않게 남은 크기와 먼저 맞춘다.
    if (reader.Failed() || count > bytes.Size() / BakeResultFile_cpp::AllocationBytes) {
        return Result<BakeResultFile>::Failure(ErrorCode::CorruptData);
    }

    if (!out.allocations.TryResize(count)) {
        return Result<BakeResultFile>::Failure(ErrorCode::OutOfMemory);
    }

    for (BakeAllocationResult& allocation : out.allocations) {
        allocation.samples = BakeResultFile_cpp::ReadTotals(reader);
        allocation.coveredTexels = reader.U32();
        allocation.invalidTexels = reader.U32();
        allocation.layers = reader.U32();
    }

    const ContentHash hash = reader.Hash();
    if (!reader.AtEnd() ||
        ContentHasher::Hash(bytes.Slice(0, bytes.Size() - ContentHash::Bytes)) != hash) {
        return Result<BakeResultFile>::Failure(ErrorCode::CorruptData);
    }

    return Result<BakeResultFile>::Success(static_cast<BakeResultFile&&>(out));
}

} // namespace rocks::ignis
