#include "SavedFields.h"
#include "WorldSaveLog.h"

#include <Core/Hash/TypeHash.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <ObjectSerialization/PartialRecord.h>
#include <Serialization/Record.h>

namespace rocks::world_save {

namespace {

Result<RecordReader> OpenSavedRecord(Allocator& allocator, Span<const uint8> record,
                                     RecordHeader& header) noexcept {
    auto read = ReadRecordHeader(record);
    if (!read) {
        return Result<RecordReader>::Failure(read.Error());
    }

    header = read.Value();
    return RecordReader::Open(allocator, record, header.schema, header.schemaVersion,
                              header.schemaVersion);
}

uint64 HashField(const FieldView& field) noexcept {
    const StringView bytes(reinterpret_cast<const char*>(field.payload.Data()),
                           field.payload.Size());
    return HashCombine(field.wireType, HashStringBytes(bytes));
}

// 저장할 수 없는 참조를 만났는지 적는다.
struct ReferenceCheck {
    bool strong = false;
};

Result<uint32> NumberSavedReference(ObjectHandle, bool weak, void* user) noexcept {
    if (weak) {
        return Result<uint32>::Success(0);
    }

    static_cast<ReferenceCheck*>(user)->strong = true;
    return Result<uint32>::Failure(ErrorCode::InvalidArgument);
}

// 저장할 때 참조를 모두 0으로 적으므로 0이 아닌 번호는 손상이다.
Result<ObjectHandle> ResolveSavedReference(uint32, bool, void*) noexcept {
    return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
}

// 클래스와 맞지 않아 쓰지 못한 값을 센다. 통째로 건너뛴 최상위 필드는 applied에서 뺀다.
class SavedFieldHooks final : public FieldCodecHooks {
public:
    explicit SavedFieldHooks(Array<Guid>& applied) noexcept : applied_(applied) {
    }

    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        ++count;
        // 최상위 필드의 보고는 경로가 비어 있다.
        if (diagnostic.kind != FieldDiagnosticKind::RetypedField || !diagnostic.path.IsEmpty()) {
            return Result<void>::Success();
        }

        const usize index = applied_.Find(diagnostic.field);
        return index == Array<Guid>::NotFound ? Result<void>::Success()
                                              : applied_.TryRemoveAtSwap(index);
    }

    uint32 count = 0;

private:
    Array<Guid>& applied_;
};

// record에서 keep이 참인 필드만 남긴다. 모두 남으면 all이 참이고 결과는 비어 있다.
template <class Keep>
Result<Array<uint8>> FilterFields(Allocator& allocator, Span<const uint8> record, bool& all,
                                  usize& kept, Keep&& keep) noexcept {
    using Out = Result<Array<uint8>>;
    RecordHeader header;
    auto reader = OpenSavedRecord(allocator, record, header);
    if (!reader) {
        return Out::Failure(reader.Error());
    }

    RecordBuilder builder(allocator, header.schema, header.schemaVersion);
    const usize count = reader.Value().FieldCount();
    for (usize index = 0; index < count; ++index) {
        auto field = reader.Value().Next();
        if (!field) {
            return Out::Failure(field.Error());
        }

        if (!keep(field.Value())) {
            continue;
        }

        if (auto added =
                builder.AddField(field.Value().id, field.Value().wireType, field.Value().payload);
            !added) {
            return Out::Failure(added.Error());
        }
    }

    kept = builder.FieldCount();
    all = kept == count;
    return all || kept == 0 ? Out::Success(Array<uint8>(allocator)) : builder.Build();
}

// 저장 때보다 버전이 오른 Record를 지금 버전으로 옮긴다. 옮길 수 없으면 Error 로그 뒤 거짓이다.
Result<bool> MigrateSavedRecord(Allocator& allocator, const TypeLease& type, uint32 stored,
                                Span<const uint8>& record, Array<uint8>& storage,
                                const SavedObjectName& name) noexcept {
    const uint32 current = type.Schema().version;
    if (stored == current) {
        return Result<bool>::Success(true);
    }

    const RecordMigration migrate = stored < current ? type.Ops().migrate : nullptr;
    if (migrate == nullptr) {
        Log::Error(LogWorldSave,
                   "The saved values of {Object} in actor {Entity} have version {Stored} of the "
                   "class {ClassId}, which has version {Current} and no migration. The level's "
                   "values are kept",
                   name.path, name.entity, stored, type.Schema().id, current);
        return Result<bool>::Success(false);
    }

    auto migrated = migrate(allocator, type.Schema().id, stored, current, record);
    if (!migrated) {
        if (migrated.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(migrated.Error());
        }

        Log::Error(LogWorldSave,
                   "The saved values of {Object} in actor {Entity} could not be migrated from "
                   "version {Stored} to {Current}: {Error}. The level's values are kept",
                   name.path, name.entity, stored, current, ErrorCodeName(migrated.Error()));
        return Result<bool>::Success(false);
    }

    storage = Move(migrated.Value());
    record = storage.View();
    return Result<bool>::Success(true);
}

} // namespace

bool IsSavedField(const FieldSchema& field) noexcept {
    return HasFlag(field.flags, FieldFlags::SaveGame) &&
           !HasFlag(field.flags, FieldFlags::Transient) &&
           !HasFlag(field.flags, FieldFlags::EditorOnly);
}

bool HasSavedFields(const TypeLease& type) noexcept {
    for (const FieldSchema& field : type.Schema().fields) {
        if (IsSavedField(field)) {
            return true;
        }
    }

    return false;
}

Result<Array<uint8>> EncodeSavedFields(Allocator& allocator, ObjectRegistry& registry,
                                       const ObjectAccessContext& access, ObjectHandle object,
                                       const SavedObjectName& name,
                                       Span<const Guid> leaveOut) noexcept {
    using Out = Result<Array<uint8>>;
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return Out::Failure(type.Error());
    }

    // 포함 필터는 struct 멤버마다 표시를 요구하므로 쓰지 않고, 표시 없는 최상위 필드를 뺀다.
    Array<Guid> skipped(allocator);
    if (auto added = skipped.TryAppend(leaveOut); !added) {
        return Out::Failure(added.Error());
    }

    for (const FieldSchema& field : type.Value().Schema().fields) {
        if (IsSavedField(field)) {
            continue;
        }

        if (auto pushed = skipped.TryPushBack(field.id); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    ReferenceCheck check;
    ObjectRecordReferences references;
    references.number = &NumberSavedReference;
    references.user = &check;
    ObjectRecordOptions options;
    options.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
    options.skipFields = skipped.View();
    auto record = EncodeObjectRecord(allocator, registry, access, object, references, options);
    if (!record && check.strong) {
        Log::Error(LogWorldSave,
                   "{Object} in actor {Entity} (class {ClassId}) has a saved field that refers to "
                   "another object. Use a soft reference or an identifier instead; its values are "
                   "not saved",
                   name.path, name.entity, type.Value().Schema().id);
    }

    return record;
}

Result<void> HashSavedFields(Allocator& allocator, Span<const uint8> record,
                             Array<SavedFieldHash>& out) noexcept {
    RecordHeader header;
    auto reader = OpenSavedRecord(allocator, record, header);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    const usize count = reader.Value().FieldCount();
    for (usize index = 0; index < count; ++index) {
        auto field = reader.Value().Next();
        if (!field) {
            return Result<void>::Failure(field.Error());
        }

        SavedFieldHash hash;
        hash.field = field.Value().id;
        hash.hash = HashField(field.Value());
        if (auto pushed = out.TryPushBack(hash); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<Array<uint8>> KeepChangedFields(Allocator& allocator, Span<const uint8> record,
                                       Span<const SavedFieldHash> baseline) noexcept {
    bool all = false;
    usize kept = 0;
    auto filtered =
        FilterFields(allocator, record, all, kept, [&](const FieldView& field) noexcept {
            for (const SavedFieldHash& before : baseline) {
                if (before.field == field.id) {
                    return before.restored || before.hash != HashField(field);
                }
            }

            return true;
        });
    if (!filtered || !all || kept == 0) {
        return filtered;
    }

    Array<uint8> copy(allocator);
    if (auto copied = copy.TryAppend(record); !copied) {
        return Result<Array<uint8>>::Failure(copied.Error());
    }

    return Result<Array<uint8>>::Success(Move(copy));
}

Result<bool> ApplySavedFields(Allocator& allocator, ConstructionContext& transaction,
                              ObjectHandle staged, Span<const uint8> record,
                              const SavedObjectName& name, Array<Guid>& applied) noexcept {
    using Out = Result<bool>;
    applied.Clear();
    auto type = transaction.AcquireType(staged);
    if (!type) {
        return Out::Failure(type.Error());
    }

    auto reject = [&](ErrorCode error) noexcept {
        applied.Clear();
        // 트랜잭션이 닫혔으면 객체가 일부만 바뀌었을 수 있다. 이 레벨은 만들 수 없다.
        if (error == ErrorCode::OutOfMemory || !transaction.CheckOpen()) {
            return Out::Failure(error);
        }

        Log::Error(LogWorldSave,
                   "The saved values of {Object} in actor {Entity} (class {ClassId}) could not be "
                   "restored: {Error}. The level's values are kept",
                   name.path, name.entity, type.Value().Schema().id, ErrorCodeName(error));
        return Out::Success(false);
    };

    auto header = ReadRecordHeader(record);
    if (!header) {
        return reject(header.Error());
    }

    Array<uint8> migrated(allocator);
    auto current = MigrateSavedRecord(allocator, type.Value(), header.Value().schemaVersion, record,
                                      migrated, name);
    if (!current || !current.Value()) {
        return current;
    }

    bool all = false;
    usize kept = 0;
    usize dropped = 0;
    ErrorCode failure = ErrorCode::None;
    auto filtered =
        FilterFields(allocator, record, all, kept, [&](const FieldView& field) noexcept {
            const usize index = type.Value().FieldIndex(field.id);
            const bool known =
                index != TypeLease::NoField && IsSavedField(type.Value().Schema().fields[index]);
            dropped += known ? 0 : 1;
            if (known) {
                if (auto pushed = applied.TryPushBack(field.id); !pushed) {
                    failure = pushed.Error();
                }
            }

            return known;
        });
    if (!filtered || failure != ErrorCode::None) {
        return reject(filtered ? failure : filtered.Error());
    }

    SavedFieldHooks hooks(applied);
    if (kept != 0) {
        PartialRecordReferences references;
        references.resolve = &ResolveSavedReference;
        PartialRecordOptions options;
        options.hooks = &hooks;
        options.policy.undeclaredEnum = UndeclaredEnumPolicy::ReportAndDefault;
        options.policy.unknownField = UnknownFieldPolicy::SkipAndReport;
        options.policy.retypedField = RetypedFieldPolicy::SkipAndReport;
        options.policy.unknownClass = UnknownClassPolicy::ReportAndNull;
        options.policy.unknownStructType = UnknownStructTypePolicy::ReportAndClear;
        if (auto written =
                ApplyPartialRecord(allocator, transaction, staged,
                                   all ? record : filtered.Value().View(), references, options);
            !written) {
            return reject(written.Error());
        }
    }

    if (dropped + hooks.count != 0) {
        Log::Warning(LogWorldSave,
                     "{Count} saved values of {Object} in actor {Entity} no longer match the class "
                     "{ClassId} and were skipped",
                     dropped + hooks.count, name.path, name.entity, type.Value().Schema().id);
    }

    return Out::Success(true);
}

} // namespace rocks::world_save
