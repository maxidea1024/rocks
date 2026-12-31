#include <Serialization/PackedRecordsWriter.h>

#include "PackedRecordWire.h"

namespace rocks {
namespace {

Result<void> WriteStructHead(ArchiveWriter& out, Guid structure, uint32 version,
                             uint32 childCount) noexcept {
    if (auto written = out.WriteGuid(structure); !written) {
        return written;
    }

    if (auto written = out.WriteU32(version); !written) {
        return written;
    }

    return out.WriteU32(childCount);
}

Result<void> WriteHeader(ArchiveWriter& out, const PackedRecordLayout& layout,
                         uint32 count) noexcept {
    if (auto written = out.WriteU8(detail::PackedRecordsFormat); !written) {
        return written;
    }

    if (auto written = out.WriteU32(count); !written) {
        return written;
    }

    if (auto written = out.WriteU32(static_cast<uint32>(layout.Nodes().Size())); !written) {
        return written;
    }

    if (auto written =
            WriteStructHead(out, layout.Structure(), layout.Version(), layout.ChildCount());
        !written) {
        return written;
    }

    for (const PackedRecordNode& node : layout.Nodes()) {
        if (auto written = out.WriteGuid(node.field); !written) {
            return written;
        }

        if (auto written = out.WriteU32(node.wireType); !written) {
            return written;
        }

        if (node.childCount == 0) {
            continue;
        }

        if (auto written = WriteStructHead(out, node.structure, node.version, node.childCount);
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<PackedRecordsWriter> PackedRecordsWriter::Begin(ArchiveWriter& out,
                                                       const PackedRecordLayout& layout,
                                                       uint32 count, uint32 maxItems,
                                                       usize maxBytes) noexcept {
    if (!layout.IsFinished() || count == 0) {
        return Result<PackedRecordsWriter>::Failure(ErrorCode::InvalidArgument);
    }

    // 행은 32 KiB 이하이고 원소 수는 u32라 곱이 u64를 넘지 않는다.
    const uint64 bytes = static_cast<uint64>(layout.HeaderBytes()) +
                         static_cast<uint64>(count) * static_cast<uint64>(layout.RowBytes());
    if (count > maxItems || bytes > static_cast<uint64>(maxBytes)) {
        return Result<PackedRecordsWriter>::Failure(ErrorCode::CapacityExceeded);
    }

    const usize end = out.ByteCount() + static_cast<usize>(bytes);
    if (auto written = WriteHeader(out, layout, count); !written) {
        return Result<PackedRecordsWriter>::Failure(written.Error());
    }

    return Result<PackedRecordsWriter>::Success(PackedRecordsWriter(out, end));
}

Result<void> PackedRecordsWriter::End() const noexcept {
    if (out_->ByteCount() != end_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace rocks
