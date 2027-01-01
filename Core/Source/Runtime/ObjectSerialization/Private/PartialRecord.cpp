#include "GraphInternal.h"
#include "PartialDecodeContext.h"
#include <ObjectSerialization/PartialRecord.h>

// staged 객체 하나에 부분 Record를 쓰는 일과 단위 감싸기다(Docs/Design/Prefab/10-Pf4Override.ko.md
// 13.4절). 문맥은 그래프 로드의 1단계(GraphValidateContext)·2단계(GraphApplyContext)를 객체 하나로
// 줄였다(StructRecord.cpp StandaloneDecodeContext와 같은 꼴). 다른 점은 참조다: 1단계가 콜백으로
// 풀고 대상 형식을 확인해 기록하며, 2단계가 같은 순서로 그 handle을 쓴다.
namespace rocks {
namespace {

using namespace graph_detail;

// 옵션 검사다(그래프 로드 CheckLoadOptions·StructRecord CheckOptions와 같은 규칙).
Result<void> CheckPartialOptions(const PartialRecordOptions& options) noexcept {
    const ObjectGraphLimits& limits = options.limits;
    if (limits.maxBytes == 0 || limits.maxValueBytes == 0 || limits.maxTotalFields == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!options.hooks &&
        (options.policy.undeclaredEnum == UndeclaredEnumPolicy::ReportAndDefault ||
         options.policy.newerVersion == NewerVersionPolicy::LoadNewerSkippingUnknown ||
         options.policy.retypedField == RetypedFieldPolicy::SkipAndReport ||
         options.policy.transientField == TransientFieldPolicy::SkipAndReport)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (DecodeFlagsOverlap(options.policy)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

// 1단계: 부분 Record의 필드를 모두 검증하고 2단계가 적용할 필드를 fields에 모은다(대상 무변경).
Result<void> ValidatePartialFields(const TypeLease& lease, RecordReader& record, Budget& budget,
                                   PartialDecodeContext& context,
                                   Array<StoredField>& fields) noexcept {
    const TypeSchema& schema = lease.Schema();
    if (auto spent = budget.Spend(record.FieldCount()); !spent) {
        return spent;
    }

    const usize stored =
        record.FieldCount() < schema.fields.Size() ? record.FieldCount() : schema.fields.Size();
    if (auto reserved = fields.TryReserve(stored); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < record.FieldCount(); ++index) {
        if (auto spent = budget.Spend(1); !spent) {
            return spent;
        }

        auto field = record.Next();
        if (!field) {
            return Result<void>::Failure(field.Error());
        }

        const usize schemaIndex = lease.FieldIndex(field.Value().id);
        if (schemaIndex == TypeLease::NoField) {
            // 에디터 데이터를 뺀 빌드의 EditorOnly 필드는 모르는 필드가 아니다(그래프 로드와 같다).
            if (IsEditorOnlyFieldId(schema, field.Value().id)) {
                continue;
            }

            if (auto skipped = detail::SkipUnknownField(context, field.Value().id); !skipped) {
                return skipped;
            }

            continue;
        }

        // 소유 목록은 노드 구조가 다시 짜고(P4-D9) 이벤트 바인딩은 값 항목이 아니다(P4-D11).
        const FieldSchema& schemaField = schema.fields[schemaIndex];
        if (IsEventField(schemaField) || schemaField.id == schema.subobjectListField) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (HasFlag(schemaField.flags, FieldFlags::Transient)) {
            if (auto skipped = detail::SkipTransientField(context, schemaField.id); !skipped) {
                return skipped;
            }

            continue;
        }

        if (context.IsExcluded(schemaField.flags) ||
            (context.Policy().includeFlags != 0 &&
             (schemaField.flags & context.Policy().includeFlags) == 0)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        // 형이 바뀐 저장 필드는 정책대로 건너뛴다(그래프 로드와 같다).
        auto retyped = detail::SkipRetypedField(context, schemaField, field.Value());
        if (!retyped) {
            return Result<void>::Failure(retyped.Error());
        }

        if (retyped.Value()) {
            continue;
        }

        auto accessor = FindOps(lease, field.Value().id, budget);
        if (!accessor) {
            return Result<void>::Failure(accessor.Error());
        }

        const bool skipped = context.IsSkipped(schemaField.flags);
        FieldScope scope(context, schemaField, schema.id, lease.FieldEnum(schemaIndex),
                         lease.FieldStruct(schemaIndex), FieldCodecFrame::NoIndex,
                         lease.FieldKeyEnum(schemaIndex));
        FieldSkipScope skip(context, skipped);
        context.BeginField();
        const uint64 before = budget.Used();
        if (auto decoded = detail::DecodeRecordField(*accessor.Value(), nullptr, ObjectHandle{},
                                                     field.Value(), context);
            !decoded) {
            return decoded;
        }

        if (skipped) {
            continue;
        }

        // 2단계는 같은 reader 호출을 다시 실행하므로 1단계 reader 작업량만큼 미리 청구한다.
        const uint64 used = budget.Used() - before;
        if (auto spent = budget.Spend(used > context.Charged() ? used - context.Charged() : 0);
            !spent) {
            return spent;
        }

        StoredField kept;
        kept.schemaIndex = schemaIndex;
        kept.ops = accessor.Value();
        kept.view = field.Value();
        if (!fields.TryPushBack(kept)) {
            platform::Fatal("Partial record field index reservation failed");
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ApplyPartialRecord(Allocator& allocator, ConstructionContext& transaction,
                                ObjectHandle staged, Span<const uint8> record,
                                const PartialRecordReferences& references,
                                const PartialRecordOptions& options) noexcept {
    if (references.resolve == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckPartialOptions(options); !checked) {
        return checked;
    }

    if (auto open = transaction.CheckOpen(); !open) {
        return open;
    }

    // staged 쓰기의 대상(이 트랜잭션의 공개 전 객체)인지 1단계 전에 판정한다.
    if (auto pending = transaction.Get<Object>(staged); !pending) {
        return Result<void>::Failure(pending.Error());
    }

    auto lease = transaction.AcquireType(staged);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    if (record.Size() > options.limits.maxBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto budget = Budget::Create(allocator, options.limits);
    if (!budget) {
        return Result<void>::Failure(budget.Error());
    }

    if (auto layout = ValidateLayout(lease.Value(), budget.Value()); !layout) {
        return layout;
    }

    const TypeSchema& schema = lease.Value().Schema();
    auto header = ReadRecordHeader(record);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    if (header.Value().schema != schema.id || header.Value().schemaVersion != schema.version) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto reader = RecordReader::Open(allocator, record, schema.id, schema.version, schema.version,
                                     budget.Value().Record(), budget.Value().Shared());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (auto counted = budget.Value().AddFields(reader.Value().FieldCount()); !counted) {
        return counted;
    }

    PartialRecords records(allocator);
    const PartialDecodeSource source{.types = transaction.Registry().Types(),
                                     .names = transaction.Registry().Names(),
                                     .transaction = &transaction};
    Array<StoredField> fields(allocator);
    {
        PartialDecodeContext validate(allocator, source, budget.Value(), options, references,
                                      records, schema.id, &reader.Value(), true);
        if (auto validated = ValidatePartialFields(lease.Value(), reader.Value(), budget.Value(),
                                                   validate, fields);
            !validated) {
            return validated;
        }
    }

    // 2단계: staged 쓰기. 실패(할당 등)는 트랜잭션을 그 오류로 고정한다(대상이 일부 바뀌었을 수
    // 있다).
    PartialDecodeContext apply(allocator, source, budget.Value(), options, references, records,
                               schema.id, nullptr, false);
    const auto fail = [&](ErrorCode code) noexcept {
        (void)transaction.Fail(code);
        return Result<void>::Failure(code);
    };
    if (auto interned = apply.InternNames(); !interned) {
        return interned;
    }

    for (const StoredField& stored : fields) {
        FieldScope scope(apply, schema.fields[stored.schemaIndex], schema.id,
                         lease.Value().FieldEnum(stored.schemaIndex),
                         lease.Value().FieldStruct(stored.schemaIndex), FieldCodecFrame::NoIndex,
                         lease.Value().FieldKeyEnum(stored.schemaIndex));
        if (auto written =
                stored.ops->decode(*stored.ops, &transaction, staged, stored.view, apply);
            !written) {
            return fail(written.Error());
        }
    }

    if (auto finished = apply.Finish(); !finished) {
        return fail(finished.Error());
    }

    return Result<void>::Success();
}

Result<UnitRecord> MakeUnitRecord(Allocator& allocator, const TypeLease& lease,
                                  Span<const Guid> path, uint32 wireType, Span<const uint8> payload,
                                  uint32 skippedFlags) noexcept {
    using Out = Result<UnitRecord>;
    if (path.IsEmpty() || path.Size() > MaxPropertyPathSteps) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 단계마다 그 Record의 schema·버전(0 = 객체, 그 뒤 = 중첩 struct)을 모은다.
    Guid schemas[MaxPropertyPathSteps];
    uint32 versions[MaxPropertyPathSteps];
    const TypeSchema& objectSchema = lease.Schema();
    schemas[0] = objectSchema.id;
    versions[0] = objectSchema.version;
    StructView view{};
    uint32 flags = 0;
    for (usize step = 0; step < path.Size(); ++step) {
        const bool top = step == 0;
        const TypeSchema& owner = top ? objectSchema : view.Schema();
        const usize index = top ? lease.FieldIndex(path[step]) : view.FieldIndex(path[step]);
        if (index == TypeLease::NoField) {
            // 에디터 데이터를 뺀 빌드의 EditorOnly 단계는 고아가 아니라 적용하지 않는 단계다.
            if (IsEditorOnlyFieldId(owner, path[step])) {
                UnitRecord skipped(allocator);
                skipped.skipped = true;
                skipped.flags = flags | static_cast<uint32>(FieldFlags::EditorOnly);
                return Out::Success(Move(skipped));
            }

            return Out::Failure(ErrorCode::NotFound);
        }

        const FieldSchema& field = owner.fields[index];
        if (IsEventField(field) || HasFlag(field.flags, FieldFlags::Transient) ||
            (top && field.id == objectSchema.subobjectListField)) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        // 경로 위 플래그의 합이 건너뛰는 플래그와 겹치면(Cooked의 EditorOnly 단계) 뒤 단계를 풀지
        // 않고 적용하지 않는다.
        flags |= field.flags;
        if ((flags & skippedFlags) != 0) {
            UnitRecord skipped(allocator);
            skipped.skipped = true;
            skipped.flags = flags;
            return Out::Success(Move(skipped));
        }

        const StructView nested = top ? lease.FieldStruct(index) : view.FieldStruct(index);
        const bool splitStruct =
            field.value.kind == ValueKind::Struct && !nested.IsEmpty() && !nested.IsAtomic();
        const bool last = step + 1 == path.Size();
        if (splitStruct == last) {
            // 중간 단계는 비Atomic 단일 struct, 끝 단계는 그 밖(단위)이어야 한다.
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        if (last) {
            auto expected = detail::FieldWireType(field, ReferenceWire);
            if (!expected) {
                return Out::Failure(expected.Error());
            }

            if (!detail::FieldAcceptsWire(field, wireType, ReferenceWire)) {
                return Out::Failure(ErrorCode::TypeMismatch);
            }

            break;
        }

        view = nested;
        schemas[step + 1] = view.Schema().id;
        versions[step + 1] = view.Schema().version;
    }

    // 안쪽부터 감싼다: 끝 단계 Record에 단위 값, 그 바깥 Record마다 안쪽 Record를 Record wire로.
    // 크기는 payload가 정한다(값 한도는 적용이 검사한다) — 감싸기는 한도로 실패하지 않는다.
    RecordLimits limits;
    limits.archive.maxTotalBytes = NumericLimits<usize>::Max();
    limits.archive.maxValueBytes = NumericLimits<usize>::Max();
    limits.archive.maxOperations = NumericLimits<uint64>::Max();
    limits.archive.maxWork = NumericLimits<uint64>::Max();
    limits.maxFields = 1;
    Array<uint8> inner(allocator);
    for (usize step = path.Size(); step-- > 0;) {
        RecordBuilder builder(allocator, schemas[step], versions[step], limits);
        const bool last = step + 1 == path.Size();
        auto added = last ? builder.AddField(path[step], wireType, payload)
                          : builder.AddField(path[step], WireType::Record, inner.View());
        if (!added) {
            return Out::Failure(added.Error());
        }

        auto built = builder.Build();
        if (!built) {
            return Out::Failure(built.Error());
        }

        inner = Move(built.Value());
    }

    UnitRecord unit(allocator);
    unit.flags = flags;
    unit.record = Move(inner);
    return Out::Success(Move(unit));
}

} // namespace rocks
