#include <Serialization/PackedRecordsReader.h>

#include "PackedRecordWire.h"
#include "WireInternal.h"

namespace rocks {
namespace {

struct StructHead {
    Guid structure;
    uint32 version = 0;
    uint32 childCount = 0;
};

Result<StructHead> ReadStructHead(ArchiveReader& archive) noexcept {
    auto structure = archive.ReadGuid();
    if (!structure) {
        return Result<StructHead>::Failure(structure.Error());
    }

    auto version = archive.ReadU32();
    if (!version) {
        return Result<StructHead>::Failure(version.Error());
    }

    auto childCount = archive.ReadU32();
    if (!childCount) {
        return Result<StructHead>::Failure(childCount.Error());
    }

    return Result<StructHead>::Success(
        StructHead{structure.Value(), version.Value(), childCount.Value()});
}

// 구성 규칙을 어긴 입력은 손상이다. 할당 실패만 그대로 돌려준다.
Result<void> AsCorrupt(Result<void> built) noexcept {
    if (built || built.Error() == ErrorCode::OutOfMemory) {
        return built;
    }

    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 노드 nodeCount개를 읽어 layout을 만든다. 열린 struct마다 남은 자식 수를 세며 내려간다.
Result<void> ReadLayout(ArchiveReader& archive, uint32 nodeCount,
                        PackedRecordLayout& layout) noexcept {
    auto root = ReadStructHead(archive);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    if (auto begun = AsCorrupt(layout.Begin(root.Value().structure, root.Value().version));
        !begun) {
        return begun;
    }

    uint32 remaining[MaxPackedRecordDepth] = {root.Value().childCount};
    uint32 depth = 1;
    for (uint32 index = 0; index < nodeCount; ++index) {
        // 남은 자식이 없는 자리에 노드가 더 있거나, 자식 수가 0인 struct다.
        if (remaining[depth - 1] == 0) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        --remaining[depth - 1];
        auto field = archive.ReadGuid();
        if (!field) {
            return Result<void>::Failure(field.Error());
        }

        auto wire = archive.ReadU32();
        if (!wire) {
            return Result<void>::Failure(wire.Error());
        }

        if (wire.Value() == static_cast<uint32>(WireType::Record)) {
            auto head = ReadStructHead(archive);
            if (!head) {
                return Result<void>::Failure(head.Error());
            }

            // 깊이 상한을 넘으면 BeginStruct가 거부하므로 remaining 밖에 쓰지 않는다.
            if (auto begun = AsCorrupt(layout.BeginStruct(field.Value(), head.Value().structure,
                                                          head.Value().version));
                !begun) {
                return begun;
            }

            remaining[depth] = head.Value().childCount;
            ++depth;
            continue;
        }

        if (auto added = AsCorrupt(layout.AddLeaf(field.Value(), wire.Value())); !added) {
            return added;
        }

        while (depth > 1 && remaining[depth - 1] == 0) {
            if (auto ended = AsCorrupt(layout.EndStruct()); !ended) {
                return ended;
            }

            --depth;
        }
    }

    // 자식이 덜 왔으면 열린 struct가 남거나 원소 struct의 자식 수가 맞지 않는다.
    if (depth != 1 || remaining[0] != 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return AsCorrupt(layout.Finish());
}

// [first, end) 노드를 자식으로 하는 struct 하나를 Record로 쓴다.
Result<void> WriteStructRecord(ArchiveWriter& out, const RecordLimits& limits,
                               Span<const PackedRecordNode> nodes, Guid structure, uint32 version,
                               uint32 first, uint32 end, Span<const uint8> row) noexcept {
    auto record = RecordWriter::Begin(out, structure, version, limits);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    for (uint32 index = first; index < end; index = nodes[index].next) {
        const PackedRecordNode& node = nodes[index];
        if (auto begun = record.Value().BeginField(node.field); !begun) {
            return begun;
        }

        const uint32 leafBytes = PackedRecordLeafBytes(node.wireType);
        auto written = leafBytes != 0 ? out.WriteRaw(row.Slice(node.rowOffset, leafBytes))
                                      : WriteStructRecord(out, limits, nodes, node.structure,
                                                          node.version, index + 1, node.next, row);
        if (!written) {
            return written;
        }

        if (auto ended = record.Value().EndField(node.wireType); !ended) {
            return ended;
        }
    }

    return record.Value().End();
}

} // namespace

Result<PackedRecordsReader> PackedRecordsReader::Open(Allocator& allocator, ArchiveReader&& payload,
                                                      uint32 maxItems) noexcept {
    ArchiveReader archive(Move(payload));
    auto format = archive.ReadU8();
    if (!format) {
        return Result<PackedRecordsReader>::Failure(format.Error());
    }

    if (format.Value() != detail::PackedRecordsFormat) {
        return Result<PackedRecordsReader>::Failure(ErrorCode::Unsupported);
    }

    auto count = archive.ReadU32();
    if (!count) {
        return Result<PackedRecordsReader>::Failure(count.Error());
    }

    auto nodeCount = archive.ReadU32();
    if (!nodeCount) {
        return Result<PackedRecordsReader>::Failure(nodeCount.Error());
    }

    // 외부 노드 수만 믿고 할당하지 않는다. 노드마다 적어도 잎 노드만큼의 byte가 있어야 한다.
    const uint32 nodes = nodeCount.Value();
    if (count.Value() == 0 || nodes == 0 || nodes > MaxPackedRecordNodes ||
        nodes > archive.Remaining() / detail::PackedRecordLeafNodeBytes) {
        return Result<PackedRecordsReader>::Failure(ErrorCode::CorruptData);
    }

    if (count.Value() > maxItems) {
        return Result<PackedRecordsReader>::Failure(ErrorCode::CapacityExceeded);
    }

    // 중복 필드 검사의 정렬 비용과 원소 수를 먼저 청구한다.
    if (auto spent = detail::WireAccess::Spend(archive, 2ull * nodes * detail::BitWidth(nodes) +
                                                            nodes + count.Value());
        !spent) {
        return Result<PackedRecordsReader>::Failure(spent.Error());
    }

    PackedRecordsReader result(allocator);
    if (auto read = ReadLayout(archive, nodes, result.layout_); !read) {
        return Result<PackedRecordsReader>::Failure(read.Error());
    }

    const uint64 rowBytes =
        static_cast<uint64>(count.Value()) * static_cast<uint64>(result.layout_.RowBytes());
    if (rowBytes != static_cast<uint64>(archive.Remaining())) {
        return Result<PackedRecordsReader>::Failure(ErrorCode::CorruptData);
    }

    auto rows = detail::WireAccess::SkipContent(archive, static_cast<usize>(rowBytes));
    if (!rows) {
        return Result<PackedRecordsReader>::Failure(rows.Error());
    }

    result.rows_ = rows.Value();
    result.count_ = count.Value();
    return Result<PackedRecordsReader>::Success(Move(result));
}

Result<PackedRecordsReader> PackedRecordsReader::OpenField(Allocator& allocator,
                                                           const RecordReader& parent,
                                                           const FieldView& field,
                                                           uint32 maxItems) noexcept {
    auto archive = detail::WireAccess::OpenFieldValue(parent, field,
                                                      static_cast<uint32>(WireType::PackedRecords));
    if (!archive) {
        return Result<PackedRecordsReader>::Failure(archive.Error());
    }

    return Open(allocator, Move(archive.Value()), maxItems);
}

Span<const uint8> PackedRecordsReader::Row(uint32 index) const noexcept {
    if (index >= count_) {
        return Span<const uint8>();
    }

    const usize rowBytes = layout_.RowBytes();
    return rows_.Slice(static_cast<usize>(index) * rowBytes, rowBytes);
}

Result<void> PackedRecordsReader::CheckBools() const noexcept {
    const usize rowBytes = layout_.RowBytes();
    for (const PackedRecordNode& node : layout_.Nodes()) {
        if (node.wireType != static_cast<uint32>(WireType::Bool)) {
            continue;
        }

        const uint8* value = rows_.Data() + node.rowOffset;
        for (uint32 index = 0; index < count_; ++index) {
            if (value[static_cast<usize>(index) * rowBytes] > 1) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PackedRecordsReader::WriteItemRecord(uint32 index, ArchiveWriter& out,
                                                  RecordLimits limits) const noexcept {
    if (index >= count_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const PackedRecordNode> nodes = layout_.Nodes();
    return WriteStructRecord(out, limits, nodes, layout_.Structure(), layout_.Version(), 0,
                             static_cast<uint32>(nodes.Size()), Row(index));
}

} // namespace rocks
