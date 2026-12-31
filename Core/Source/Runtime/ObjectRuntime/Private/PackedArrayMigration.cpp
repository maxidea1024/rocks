#include "PackedArrayMigration.h"

#include <Object/ArrayFieldCodec.h>
#include <Serialization/PackedRecordsWriter.h>

namespace rocks::detail {
namespace {

bool HasOlderStruct(StructView view, Span<const PackedRecordNode> nodes, uint32 first, uint32 end,
                    FieldDecodeContext& context) noexcept {
    const TypeSchema& schema = view.Schema();
    for (uint32 at = first; at < end; at = nodes[at].next) {
        const PackedRecordNode& node = nodes[at];
        if (node.wireType != PackedStructWire) {
            continue;
        }

        const usize index = view.FieldIndex(node.field);
        if (index == StructView::NoField) {
            continue;
        }

        const FieldSchema& member = schema.fields[index];
        const StructView nested = view.FieldStruct(index);
        if (HasFlag(member.flags, FieldFlags::Transient) ||
            member.value.kind != ValueKind::Struct || nested.IsEmpty() ||
            nested.Schema().id != node.structure) {
            continue;
        }

        FieldScope scope(context, member, schema.id, view.FieldEnum(index), nested);
        if (context.ExcludesCurrent() || context.SkipsCurrent()) {
            continue;
        }

        if (node.version < nested.Schema().version ||
            HasOlderStruct(nested, nodes, at + 1, node.next, context)) {
            return true;
        }
    }

    return false;
}

// 원소 Record를 올리고 다시 모으는 동안의 공통 값이다.
struct MigrationRun {
    FieldDecodeContext& context;
    const PackedDecodeSpace& space;

    RecordLimits Limits() const noexcept {
        return {space.archive, space.maxFields};
    }
};

// record(view의 struct Record 하나)를 out에 지금 버전으로 쓴다. 바깥을 먼저 올리고 그 결과의 안쪽
// struct를 올린다. 건너뛰는 멤버는 뒤의 검증이 값을 보도록 남기되, 다른 버전의 struct면 지금
// 스키마로 볼 수 없으므로 뺀다. 그 밖의 필드는 그대로 옮긴다.
Result<void> UpgradeRecord(const MigrationRun& run, StructView view, Span<const uint8> record,
                           ArchiveWriter& out) noexcept {
    const TypeSchema& schema = view.Schema();
    auto header = ReadRecordHeader(record);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    Array<uint8> migrated(*run.space.allocator);
    if (header.Value().schemaVersion < schema.version) {
        auto result = run.context.MigrateDetached(schema.id, header.Value().schemaVersion,
                                                  schema.version, record, view.StructOps().migrate);
        if (!result) {
            return Result<void>::Failure(result.Error());
        }

        migrated = Move(result.Value());
        record = migrated.View();
        header = ReadRecordHeader(record);
        if (!header) {
            return Result<void>::Failure(header.Error());
        }

        // 이관 결과는 믿지 않는다. 정확히 지금 버전이어야 한다.
        if (header.Value().schemaVersion != schema.version) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    const uint32 version = header.Value().schemaVersion;
    auto reader =
        RecordReader::Open(*run.space.allocator, record, schema.id, version, version, run.Limits());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto writer = RecordWriter::Begin(out, schema.id, version, run.Limits());
    if (!writer) {
        return Result<void>::Failure(writer.Error());
    }

    for (usize count = reader.Value().FieldCount(); count != 0; --count) {
        auto field = reader.Value().Next();
        if (!field) {
            return Result<void>::Failure(field.Error());
        }

        const FieldView& stored = field.Value();
        const usize index = view.FieldIndex(stored.id);
        StructView nested;
        bool upgrade = false;
        bool skipped = false;
        if (index != StructView::NoField &&
            !HasFlag(schema.fields[index].flags, FieldFlags::Transient)) {
            const FieldSchema& member = schema.fields[index];
            nested = view.FieldStruct(index);
            FieldScope scope(run.context, member, schema.id, view.FieldEnum(index), nested);
            const bool excluded = run.context.ExcludesCurrent();
            skipped = !excluded && run.context.SkipsCurrent();
            upgrade = !excluded && stored.wireType == PackedStructWire &&
                      member.value.kind == ValueKind::Struct && !nested.IsEmpty();
        }

        if (upgrade) {
            auto inner = ReadRecordHeader(stored.payload);
            if (!inner) {
                return Result<void>::Failure(inner.Error());
            }

            upgrade = inner.Value().schema == nested.Schema().id;
            if (upgrade && skipped && inner.Value().schemaVersion != nested.Schema().version) {
                continue;
            }
        }

        if (auto begun = writer.Value().BeginField(stored.id); !begun) {
            return begun;
        }

        if (upgrade) {
            FieldScope scope(run.context, schema.fields[index], schema.id, view.FieldEnum(index),
                             nested);
            if (auto written = UpgradeRecord(run, nested, stored.payload, out); !written) {
                return written;
            }
        } else if (auto written = out.WriteRaw(stored.payload); !written) {
            return written;
        }

        if (auto ended = writer.Value().EndField(stored.wireType); !ended) {
            return ended;
        }
    }

    return writer.Value().End();
}

// 구성을 만들 수 없는 결과(거짓)와 진짜 실패를 가른다. 할당 실패만 실패다.
Result<bool> LayoutStep(const Result<void>& step) noexcept {
    if (!step && step.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<bool>::Success(static_cast<bool>(step));
}

// record 안의 필드들을 layout의 지금 열린 struct에 더한다. 숫자 잎과 struct뿐이 아니면 거짓이다.
Result<bool> AppendLayout(const MigrationRun& run, Span<const uint8> record,
                          const RecordHeader& header, PackedRecordLayout& layout) noexcept {
    auto reader = RecordReader::Open(*run.space.allocator, record, header.schema,
                                     header.schemaVersion, header.schemaVersion, run.Limits());
    if (!reader) {
        return Result<bool>::Failure(reader.Error());
    }

    for (usize count = reader.Value().FieldCount(); count != 0; --count) {
        auto field = reader.Value().Next();
        if (!field) {
            return Result<bool>::Failure(field.Error());
        }

        const FieldView& stored = field.Value();
        if (stored.wireType != PackedStructWire) {
            const uint32 leafBytes = PackedRecordLeafBytes(stored.wireType);
            if (leafBytes == 0 || stored.payload.Size() != leafBytes) {
                return Result<bool>::Success(false);
            }

            auto added = LayoutStep(layout.AddLeaf(stored.id, stored.wireType));
            if (!added || !added.Value()) {
                return added;
            }

            continue;
        }

        auto inner = ReadRecordHeader(stored.payload);
        if (!inner) {
            return Result<bool>::Failure(inner.Error());
        }

        // 깊이 상한을 넘으면 BeginStruct가 거절하므로 이 재귀는 그 깊이에서 멈춘다.
        auto begun = LayoutStep(
            layout.BeginStruct(stored.id, inner.Value().schema, inner.Value().schemaVersion));
        if (!begun || !begun.Value()) {
            return begun;
        }

        auto appended = AppendLayout(run, stored.payload, inner.Value(), layout);
        if (!appended || !appended.Value()) {
            return appended;
        }

        auto ended = LayoutStep(layout.EndStruct());
        if (!ended || !ended.Value()) {
            return ended;
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> BuildLayout(const MigrationRun& run, Span<const uint8> record,
                         PackedRecordLayout& layout) noexcept {
    auto header = ReadRecordHeader(record);
    if (!header) {
        return Result<bool>::Failure(header.Error());
    }

    auto begun = LayoutStep(layout.Begin(header.Value().schema, header.Value().schemaVersion));
    if (!begun || !begun.Value()) {
        return begun;
    }

    auto appended = AppendLayout(run, record, header.Value(), layout);
    if (!appended || !appended.Value()) {
        return appended;
    }

    return LayoutStep(layout.Finish());
}

// record의 필드가 구성 [first, end)와 순서까지 같으면 잎의 값을 row에 잇는다. 다르면 거짓이다.
Result<bool> AppendRow(const MigrationRun& run, Span<const uint8> record, Guid structure,
                       uint32 version, Span<const PackedRecordNode> nodes, uint32 first, uint32 end,
                       ArchiveWriter& row) noexcept {
    auto header = ReadRecordHeader(record);
    if (!header) {
        return Result<bool>::Failure(header.Error());
    }

    if (header.Value().schema != structure || header.Value().schemaVersion != version) {
        return Result<bool>::Success(false);
    }

    auto reader =
        RecordReader::Open(*run.space.allocator, record, structure, version, version, run.Limits());
    if (!reader) {
        return Result<bool>::Failure(reader.Error());
    }

    uint32 at = first;
    for (usize count = reader.Value().FieldCount(); count != 0; --count) {
        auto field = reader.Value().Next();
        if (!field) {
            return Result<bool>::Failure(field.Error());
        }

        const FieldView& stored = field.Value();
        if (at >= end || nodes[at].field != stored.id || nodes[at].wireType != stored.wireType) {
            return Result<bool>::Success(false);
        }

        const PackedRecordNode& node = nodes[at];
        if (stored.wireType == PackedStructWire) {
            auto appended = AppendRow(run, stored.payload, node.structure, node.version, nodes,
                                      at + 1, node.next, row);
            if (!appended || !appended.Value()) {
                return appended;
            }
        } else {
            if (stored.payload.Size() != PackedRecordLeafBytes(node.wireType)) {
                return Result<bool>::Success(false);
            }

            if (auto written = row.WriteRaw(stored.payload); !written) {
                return Result<bool>::Failure(written.Error());
            }
        }

        at = node.next;
    }

    return Result<bool>::Success(at == end);
}

// 이관한 원소를 묶음 하나로 out에 쓴다. 결과의 구성이 원소마다 다르거나 숫자가 아닌 필드가 있으면
// 거짓이고 out의 내용은 버린다.
Result<bool> GatherPacked(const MigrationRun& run, StructView view,
                          const PackedRecordsReader& reader, ArchiveWriter& out) noexcept {
    Allocator& allocator = *run.space.allocator;
    ArchiveWriter item(allocator, run.space.archive);
    ArchiveWriter upgraded(allocator, run.space.archive);
    ArchiveWriter row(allocator, run.space.archive);
    PackedRecordLayout layout(allocator);
    Result<PackedRecordsWriter> packed =
        Result<PackedRecordsWriter>::Failure(ErrorCode::InvalidArgument);
    for (uint32 index = 0; index < reader.ItemCount(); ++index) {
        item.Clear();
        upgraded.Clear();
        row.Clear();
        if (auto written = reader.WriteItemRecord(index, item, run.Limits()); !written) {
            return Result<bool>::Failure(written.Error());
        }

        if (auto written = UpgradeRecord(run, view, item.View(), upgraded); !written) {
            return Result<bool>::Failure(written.Error());
        }

        if (index == 0) {
            auto built = BuildLayout(run, upgraded.View(), layout);
            if (!built || !built.Value()) {
                return built;
            }

            packed = PackedRecordsWriter::Begin(out, layout, reader.ItemCount(), MaxArrayElements,
                                                run.space.archive.maxValueBytes);
            if (!packed) {
                return Result<bool>::Failure(packed.Error());
            }
        }

        const Span<const PackedRecordNode> nodes = layout.Nodes();
        auto appended = AppendRow(run, upgraded.View(), layout.Structure(), layout.Version(), nodes,
                                  0, static_cast<uint32>(nodes.Size()), row);
        if (!appended || !appended.Value()) {
            return appended;
        }

        if (auto written = out.WriteRaw(row.View()); !written) {
            return Result<bool>::Failure(written.Error());
        }
    }

    if (auto ended = packed.Value().End(); !ended) {
        return Result<bool>::Failure(ended.Error());
    }

    return Result<bool>::Success(true);
}

// 이관한 원소를 RecordList로 out에 쓴다.
Result<void> GatherList(const MigrationRun& run, StructView view, const PackedRecordsReader& reader,
                        ArchiveWriter& out) noexcept {
    auto list = RecordListWriter::Begin(out, reader.ItemCount(),
                                        ArrayRecordListLimits(run.space.archive.maxValueBytes));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    ArchiveWriter item(*run.space.allocator, run.space.archive);
    for (uint32 index = 0; index < reader.ItemCount(); ++index) {
        item.Clear();
        if (auto written = reader.WriteItemRecord(index, item, run.Limits()); !written) {
            return written;
        }

        if (auto begun = list.Value().BeginItem(); !begun) {
            return begun;
        }

        if (auto written = UpgradeRecord(run, view, item.View(), out); !written) {
            return written;
        }

        if (auto ended = list.Value().EndItem(); !ended) {
            return ended;
        }
    }

    return list.Value().End();
}

// 모은 값 하나를 지금 필드의 ID로 감싼 Record를 만든다. packed가 참이면 묶음을 시도하고, 묶을 수
// 없으면 거짓이다.
Result<bool> GatherRecord(const MigrationRun& run, StructView view,
                          const PackedRecordsReader& reader, bool packed,
                          ArchiveWriter& out) noexcept {
    const TypeSchema& schema = view.Schema();
    auto record = RecordWriter::Begin(out, schema.id, schema.version, run.Limits());
    if (!record) {
        return Result<bool>::Failure(record.Error());
    }

    if (auto begun = record.Value().BeginField(run.context.Field().id); !begun) {
        return Result<bool>::Failure(begun.Error());
    }

    if (packed) {
        auto gathered = GatherPacked(run, view, reader, out);
        if (!gathered || !gathered.Value()) {
            return gathered;
        }
    } else if (auto gathered = GatherList(run, view, reader, out); !gathered) {
        return Result<bool>::Failure(gathered.Error());
    }

    const WireType wire = packed ? WireType::PackedRecords : WireType::RecordList;
    if (auto ended = record.Value().EndField(static_cast<uint32>(wire)); !ended) {
        return Result<bool>::Failure(ended.Error());
    }

    if (auto ended = record.Value().End(); !ended) {
        return Result<bool>::Failure(ended.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace

bool NeedsPackedMigration(StructView view, const PackedRecordLayout& layout,
                          FieldDecodeContext& context) noexcept {
    const Span<const PackedRecordNode> nodes = layout.Nodes();
    return layout.Version() < view.Schema().version ||
           HasOlderStruct(view, nodes, 0, static_cast<uint32>(nodes.Size()), context);
}

Result<Span<const uint8>> MigratePackedArray(StructView view, const PackedRecordsReader& reader,
                                             FieldDecodeContext& context) noexcept {
    const TypeSchema& schema = view.Schema();
    const PackedRecordLayout& layout = reader.Layout();
    if (!context.IsRecording()) {
        return context.MigrateStruct(schema.id, layout.Version(), schema.version, {});
    }

    auto space = context.OpenPackedSpace();
    if (!space) {
        return Result<Span<const uint8>>::Failure(space.Error());
    }

    // 펼친 Record의 byte가 아니라 원소마다 노드 수 + 행 크기를 센다. 콜백을 부르기 전에 청구한다.
    const uint64 rowWork = uint64{layout.RowBytes()} + layout.Nodes().Size();
    const uint64 work = rowWork * reader.ItemCount();
    if (auto spent = context.Spend(work); !spent) {
        return Result<Span<const uint8>>::Failure(spent.Error());
    }

    const MigrationRun run{context, space.Value()};
    ArchiveWriter out(*space.Value().allocator, space.Value().archive);
    auto gathered = GatherRecord(run, view, reader, true, out);
    if (gathered && !gathered.Value()) {
        // 이관 함수는 순수 함수라 처음부터 다시 부른다. 작업량도 다시 청구한다.
        if (auto spent = context.Spend(work); !spent) {
            return Result<Span<const uint8>>::Failure(spent.Error());
        }

        out.Clear();
        gathered = GatherRecord(run, view, reader, false, out);
    }

    if (!gathered) {
        return Result<Span<const uint8>>::Failure(gathered.Error());
    }

    return context.KeepMigratedField(schema.id, layout.Version(), out.TakeBytes());
}

} // namespace rocks::detail
