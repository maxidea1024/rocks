#include "GraphNodeRecord.h"

#include "GraphNodeDocument.h"

#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/Record.h>

namespace rocks::editor::detail {

namespace {

// path가 빈 경로가 아니고 단계 수가 상한 안이며 선택자가 없는지다.
bool IsGraphNodeFieldPath(Span<const PathStep> path) noexcept {
    if (path.IsEmpty() || path.Size() > MaxPropertyPathSteps) {
        return false;
    }

    for (const PathStep& step : path) {
        if (step.selector != PathSelector::None) {
            return false;
        }
    }

    return true;
}

// record를 자기 header의 struct·버전으로 연다.
Result<RecordReader> OpenGraphNodeRecord(Allocator& allocator, Span<const uint8> record,
                                         RecordHeader& header) noexcept {
    auto read = ReadRecordHeader(record);
    if (!read) {
        return Result<RecordReader>::Failure(read.Error());
    }

    header = read.Value();
    return RecordReader::Open(allocator, record, header.schema, header.schemaVersion,
                              header.schemaVersion);
}

// 필드 하나를 찾는다(없으면 found 거짓).
Result<void> FindGraphNodeField(RecordReader& reader, Guid id, FieldView& field,
                                bool& found) noexcept {
    auto read = reader.Find(id);
    found = read.IsOk();
    if (!read) {
        return read.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                   : Result<void>::Failure(read.Error());
    }

    field = read.Value();
    return Result<void>::Success();
}

// record의 최상위 필드 id를 out에 더한다(이미 있으면 그대로).
Result<void> ListGraphNodeFields(Allocator& allocator, Span<const uint8> record,
                                 Array<Guid>& out) noexcept {
    RecordHeader header;
    auto reader = OpenGraphNodeRecord(allocator, record, header);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    const usize count = reader.Value().FieldCount();
    for (usize index = 0; index < count; ++index) {
        auto field = reader.Value().Next();
        if (!field) {
            return Result<void>::Failure(field.Error());
        }

        if (out.Contains(field.Value().id)) {
            continue;
        }

        if (auto added = out.TryPushBack(field.Value().id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<bool> SameGraphNodeField(Allocator& allocator, Span<const uint8> left,
                                Span<const uint8> right, Span<const PathStep> path) noexcept {
    if (!IsGraphNodeFieldPath(path)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    Guid fields[MaxPropertyPathSteps];
    for (usize index = 0; index < path.Size(); ++index) {
        fields[index] = path[index].fieldId;
    }

    const Span<const Guid> ids(fields, path.Size());
    RecordUnit first;
    RecordUnit second;
    bool hasFirst = false;
    bool hasSecond = false;
    if (auto read = FindRecordUnit(allocator, left, ids, first, hasFirst); !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (auto read = FindRecordUnit(allocator, right, ids, second, hasSecond); !read) {
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(
        hasFirst == hasSecond &&
        (!hasFirst ||
         (first.wireType == second.wireType && SameGraphNodeBytes(first.payload, second.payload))));
}

Result<void> CopyGraphNodeField(Allocator& allocator, Span<const uint8> record,
                                Span<const uint8> source, Span<const PathStep> path,
                                Array<uint8>& out) noexcept {
    if (!IsGraphNodeFieldPath(path)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RecordHeader header;
    RecordHeader sourceHeader;
    auto reader = OpenGraphNodeRecord(allocator, record, header);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto sourceReader = OpenGraphNodeRecord(allocator, source, sourceHeader);
    if (!sourceReader) {
        return Result<void>::Failure(sourceReader.Error());
    }

    if (header.schema != sourceHeader.schema ||
        header.schemaVersion != sourceHeader.schemaVersion) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const Guid target = path[0].fieldId;
    FieldView replacement;
    bool hasReplacement = false;
    if (auto found = FindGraphNodeField(sourceReader.Value(), target, replacement, hasReplacement);
        !found) {
        return found;
    }

    // 중첩 struct면 안쪽 필드만 바꾼 Record가 이 필드의 새 값이다.
    Array<uint8> nested(allocator);
    if (path.Size() > 1) {
        FieldView current;
        bool hasCurrent = false;
        if (auto found = FindGraphNodeField(reader.Value(), target, current, hasCurrent); !found) {
            return found;
        }

        if (!hasCurrent || !hasReplacement) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const uint32 recordWire = static_cast<uint32>(WireType::Record);
        if (current.wireType != recordWire || replacement.wireType != recordWire) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (auto copied = CopyGraphNodeField(allocator, current.payload, replacement.payload,
                                             path.Mid(1), nested);
            !copied) {
            return copied;
        }

        replacement.payload = nested.View();
    }

    RecordBuilder builder(allocator, header.schema, header.schemaVersion);
    const usize count = reader.Value().FieldCount();
    bool written = false;
    for (usize index = 0; index < count; ++index) {
        auto field = reader.Value().Next();
        if (!field) {
            return Result<void>::Failure(field.Error());
        }

        FieldView value = field.Value();
        if (value.id == target) {
            if (!hasReplacement) {
                continue;
            }

            value = replacement;
            written = true;
        }

        if (auto added = builder.AddField(value.id, value.wireType, value.payload); !added) {
            return added;
        }
    }

    if (hasReplacement && !written) {
        if (auto added =
                builder.AddField(replacement.id, replacement.wireType, replacement.payload);
            !added) {
            return added;
        }
    }

    auto built = builder.Build();
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    out = Move(built.Value());
    return Result<void>::Success();
}

Result<void> RebaseGraphNodeRecord(Allocator& allocator, Span<const uint8> record,
                                   Span<const uint8> before, Span<const uint8> edited,
                                   Array<uint8>& out) noexcept {
    Array<Guid> fields(allocator);
    if (auto listed = ListGraphNodeFields(allocator, before, fields); !listed) {
        return listed;
    }

    if (auto listed = ListGraphNodeFields(allocator, edited, fields); !listed) {
        return listed;
    }

    Array<uint8> rebased(allocator);
    if (auto copied = rebased.TryAppend(record); !copied) {
        return copied;
    }

    for (const Guid field : fields) {
        const PathStep path[] = {{field}};
        auto same = SameGraphNodeField(allocator, before, edited, path);
        if (!same) {
            return Result<void>::Failure(same.Error());
        }

        if (same.Value()) {
            continue;
        }

        Array<uint8> next(allocator);
        if (auto copied = CopyGraphNodeField(allocator, rebased.View(), edited, path, next);
            !copied) {
            return copied;
        }

        rebased = Move(next);
    }

    out = Move(rebased);
    return Result<void>::Success();
}

} // namespace rocks::editor::detail
