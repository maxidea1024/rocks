#include "GraphInternal.h"
#include <Core/Text/NamePool.h>
#include <ObjectSerialization/PartialRecord.h>

// staged 객체 하나에 부분 Record를 쓰는 일과 단위 감싸기다(Docs/Design/Prefab/10-Pf4Override.ko.md
// 13.4절). 문맥은 그래프 로드의 1단계(GraphValidateContext)·2단계(GraphApplyContext)를 객체 하나로
// 줄였다(StructRecord.cpp StandaloneDecodeContext와 같은 꼴). 다른 점은 참조다: 1단계가 콜백으로
// 풀고 대상 형식을 확인해 기록하며, 2단계가 같은 순서로 그 handle을 쓴다.
namespace rocks {
namespace {

using namespace graph_detail;

// 1단계가 푼 참조 하나다(방문 순서).
struct ResolvedReference {
    uint32 wire = 0;
    bool weak = false;
    ObjectHandle handle{};
};

// 1단계가 기록하고 2단계가 같은 순서로 소비하는 것이다.
struct PartialRecords {
    explicit PartialRecords(Allocator& allocator) noexcept
        : migrations(allocator), names(allocator), classes(allocator), instanced(allocator),
          references(allocator) {
    }

    Array<StoredStructMigration> migrations;
    Array<StoredName> names;
    Array<StoredClassReference> classes;
    Array<StoredInstancedStruct> instanced;
    Array<ResolvedReference> references;
};

// 부분 Record 해석 문맥이다. validate 참이면 1단계(공유 예산 — 2단계 몫까지 청구, 대상 무변경),
// 거짓이면 2단계(같은 크기 한도·무제한 작업, 기록 소비)다.
class PartialDecodeContext final : public FieldDecodeContext {
public:
    PartialDecodeContext(Allocator& allocator, ConstructionContext& transaction, Budget& budget,
                         const PartialRecordOptions& options,
                         const PartialRecordReferences& references, PartialRecords& records,
                         TypeId type, const RecordReader* record, bool validate) noexcept
        : FieldDecodeContext(options.policy, options.hooks, ReferenceWire), allocator_(allocator),
          transaction_(transaction), budget_(budget), references_(references), records_(records),
          record_(record), validate_(validate), scratch_(allocator, budget),
          observation_(allocator, budget, false), skippedMigrations_(allocator) {
        SetObject(type, 0);
        SetRecording(validate);
    }

    // 필드 하나의 해석 전에 부른다(1단계 문맥 청구를 필드마다 센다).
    void BeginField() noexcept {
        charged_ = 0;
    }

    uint64 Charged() const noexcept {
        return charged_;
    }

    // 2단계가 기록을 모두 소비했는지다(남으면 두 단계의 방문 순서가 어긋난 계약 위반).
    Result<void> Finish() const noexcept {
        if (!validate_ &&
            (migration_ != records_.migrations.Size() || name_ != records_.names.Size() ||
             class_ != records_.classes.Size() || instanced_ != records_.instanced.Size() ||
             reference_ != records_.references.Size())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<void>::Success();
    }

    Result<RecordScope> OpenRecord(const FieldView& field, TypeId expected, uint32 minVersion,
                                   uint32 maxVersion) noexcept override {
        if (field.wireType != static_cast<uint32>(WireType::Record)) {
            return Result<RecordScope>::Failure(ErrorCode::TypeMismatch);
        }

        if (!validate_) {
            if (RecordReader* parent = CurrentRecord()) {
                return Push(parent->OpenRecordField(allocator_, field, expected, minVersion,
                                                    maxVersion, budget_.limits.maxTotalFields));
            }

            return Push(RecordReader::Open(allocator_, field.payload, expected, minVersion,
                                           maxVersion,
                                           {Unlimited(), budget_.limits.maxTotalFields}));
        }

        const RecordReader* parent = CurrentRecord() ? CurrentRecord() : record_;
        if (!parent) {
            return Result<RecordScope>::Failure(ErrorCode::InvalidArgument);
        }

        // 최상위 struct는 2단계가 독립 reader로 다시 열며 payload byte를 청구하므로 그만큼 미리
        // 청구한다(그래프 1단계와 같다).
        if (!CurrentRecord()) {
            if (auto spent = Charge(field.payload.Size()); !spent) {
                return Result<RecordScope>::Failure(spent.Error());
            }
        }

        return Push(parent->OpenRecordField(allocator_, field, expected, minVersion, maxVersion,
                                            budget_.RemainingFields()));
    }

    Result<RecordScope> OpenRecordBytes(Span<const uint8> record, TypeId expected,
                                        uint32 minVersion, uint32 maxVersion) noexcept override {
        if (!validate_) {
            if (RecordReader* parent = CurrentRecord()) {
                return Push(parent->OpenNestedRecord(allocator_, record, expected, minVersion,
                                                     maxVersion, budget_.limits.maxTotalFields));
            }

            return Push(RecordReader::Open(allocator_, record, expected, minVersion, maxVersion,
                                           {Unlimited(), budget_.limits.maxTotalFields}));
        }

        const RecordReader* parent = CurrentRecord() ? CurrentRecord() : record_;
        if (!parent) {
            return Result<RecordScope>::Failure(ErrorCode::InvalidArgument);
        }

        // 최상위 필드의 내용은 2단계가 단독 reader로 넘기고 단독 Record로 다시 열므로 그 두 배를
        // 미리 청구한다(그래프 1단계와 같다).
        if (!CurrentRecord()) {
            uint64 work = 0;
            if (!TryMultiply(uint64{record.Size()}, uint64{2}, work)) {
                return Result<RecordScope>::Failure(ErrorCode::CapacityExceeded);
            }

            if (auto spent = Charge(work); !spent) {
                return Result<RecordScope>::Failure(spent.Error());
            }
        }

        return Push(parent->OpenNestedRecord(allocator_, record, expected, minVersion, maxVersion,
                                             budget_.RemainingFields()));
    }

    // 마이그레이션 결과는 정확히 현재 버전으로 다시 검사한다(콜백 결과를 신뢰하지 않는다).
    Result<RecordScope> OpenMigratedRecord(Span<const uint8> record, TypeId expected,
                                           uint32 version) noexcept override {
        if (!validate_) {
            return Push(RecordReader::Open(allocator_, record, expected, version, version,
                                           {Unlimited(), budget_.limits.maxTotalFields}));
        }

        return Push(RecordReader::Open(allocator_, record, expected, version, version,
                                       budget_.Record(), budget_.Shared()));
    }

    Result<RecordListReader> OpenRecordList(const FieldView& field,
                                            TypeId itemSchema) noexcept override {
        if (field.wireType != static_cast<uint32>(WireType::RecordList)) {
            return Result<RecordListReader>::Failure(ErrorCode::TypeMismatch);
        }

        if (!validate_) {
            if (RecordReader* parent = CurrentRecord()) {
                return RecordListReader::OpenField(*parent, field, itemSchema, 1,
                                                   NumericLimits<uint32>::Max(),
                                                   ArrayLoadLimits(budget_.limits));
            }

            return RecordListReader::Open(
                allocator_, field.payload, itemSchema, 1, NumericLimits<uint32>::Max(),
                {Unlimited(), budget_.limits.maxTotalFields}, ArrayLoadLimits(budget_.limits));
        }

        const RecordReader* parent = CurrentRecord() ? CurrentRecord() : record_;
        if (!parent) {
            return Result<RecordListReader>::Failure(ErrorCode::InvalidArgument);
        }

        // 최상위 목록은 2단계가 독립 reader로 다시 열며 항목 byte를 청구하므로 미리 청구한다.
        if (!CurrentRecord()) {
            if (auto spent = Charge(field.payload.Size()); !spent) {
                return Result<RecordListReader>::Failure(spent.Error());
            }
        }

        // 항목 수 한도는 남은 원소 누계로도 건다(그래프 1단계와 같다).
        RecordListLimits limits = ArrayLoadLimits(budget_.limits);
        const uint32 remaining = budget_.RemainingElements();
        limits.maxItems = remaining < limits.maxItems ? remaining : limits.maxItems;
        return RecordListReader::OpenField(*parent, field, itemSchema, 1,
                                           NumericLimits<uint32>::Max(), limits);
    }

    Result<RecordScope> OpenListItem(RecordListReader& list, usize index) noexcept override {
        return Push(list.OpenItem(index, validate_ ? budget_.RemainingFields()
                                                   : budget_.limits.maxTotalFields));
    }

    Result<Span<const uint8>> MigrateStruct(TypeId type, uint32 fromVersion, uint32 toVersion,
                                            Span<const uint8> record) noexcept override {
        if (!validate_) {
            if (migration_ >= records_.migrations.Size()) {
                return Result<Span<const uint8>>::Failure(ErrorCode::InvalidArgument);
            }

            const StoredStructMigration& stored = records_.migrations[migration_];
            if (stored.type != type || stored.from != fromVersion) {
                return Result<Span<const uint8>>::Failure(ErrorCode::InvalidArgument);
            }

            ++migration_;
            return Result<Span<const uint8>>::Success(stored.bytes.View());
        }

        const FieldCodecFrame* frame = Current();
        if (!frame || frame->structure.IsEmpty()) {
            return Result<Span<const uint8>>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto spent = Charge(record.Size()); !spent) {
            return Result<Span<const uint8>>::Failure(spent.Error());
        }

        auto migrated = MigrateDetached(type, fromVersion, toVersion, record,
                                        frame->structure.StructOps().migrate);
        if (!migrated) {
            return Result<Span<const uint8>>::Failure(migrated.Error());
        }

        return KeepMigratedField(type, fromVersion, Move(migrated.Value()));
    }

    Result<Array<uint8>> MigrateDetached(TypeId type, uint32 fromVersion, uint32 toVersion,
                                         Span<const uint8> record,
                                         RecordMigration own) noexcept override {
        // 부분 Record는 옵션 override가 없다 — 타입이 등록한 마이그레이션만 쓴다.
        if (!own) {
            return Result<Array<uint8>>::Failure(ErrorCode::Unsupported);
        }

        return own(allocator_, type, fromVersion, toVersion, record);
    }

    Result<Span<const uint8>> KeepMigratedField(TypeId type, uint32 fromVersion,
                                                Array<uint8>&& content) noexcept override {
        const usize bytes = content.Size();
        if (bytes > budget_.limits.maxBytes ||
            bytes > budget_.limits.maxMigrationBytes - budget_.migrationBytes) {
            return Result<Span<const uint8>>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto spent = Charge(bytes); !spent) {
            return Result<Span<const uint8>>::Failure(spent.Error());
        }

        // 건너뛰는 값의 결과는 2단계가 소비하지 않으므로 이 문맥 동안만 사는 보관에 둔다.
        Array<StoredStructMigration>& kept = Skipping() ? skippedMigrations_ : records_.migrations;
        StoredStructMigration stored(allocator_);
        stored.type = type;
        stored.from = fromVersion;
        stored.bytes = Move(content);
        if (!kept.TryPushBack(Move(stored))) {
            return Result<Span<const uint8>>::Failure(ErrorCode::OutOfMemory);
        }

        budget_.migrationBytes += bytes;
        return Result<Span<const uint8>>::Success(kept[kept.Size() - 1].bytes.View());
    }

    Result<PackedDecodeSpace> OpenPackedSpace() noexcept override {
        return Result<PackedDecodeSpace>::Success(MakePackedDecodeSpace(
            allocator_, budget_.limits, budget_.limits.maxMigrationBytes - budget_.migrationBytes,
            budget_.limits.maxTotalElements - budget_.elements));
    }

    Result<void> AddFields(usize count) noexcept override {
        return validate_ ? budget_.AddFields(count) : Result<void>::Success();
    }

    Result<void> AddElements(usize count) noexcept override {
        return validate_ ? budget_.AddElements(count) : Result<void>::Success();
    }

    // ClassRef 판정은 1단계만 한다(2단계는 기록을 소비한다).
    Result<TypeLease> AcquireClassReference(TypeId type, TypeId base) noexcept override {
        return detail::CheckClassReferenceLease(transaction_.Registry().Types().Acquire(type), base,
                                                nullptr);
    }

    Result<void> CollectClassReference(TypeId stored, bool nulled) noexcept override {
        if (auto spent = Charge(sizeof(StoredClassReference)); !spent) {
            return spent;
        }

        if (!records_.classes.TryPushBack(StoredClassReference{stored, nulled})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    Result<TypeId> TakeClassReference(TypeId stored) noexcept override {
        if (class_ >= records_.classes.Size() || !(records_.classes[class_].stored == stored)) {
            return Result<TypeId>::Failure(ErrorCode::InvalidArgument);
        }

        const bool nulled = records_.classes[class_++].nulled;
        return Result<TypeId>::Success(nulled ? TypeId{} : stored);
    }

    // InstancedStruct 판정은 1단계만 TypeRegistry를 조회한다(그래프 1단계와 같다).
    Result<TypeLease> AcquireInstancedStructType(TypeId type) noexcept override {
        if (auto spent = Charge(1); !spent) {
            return Result<TypeLease>::Failure(spent.Error());
        }

        return transaction_.Registry().Types().AcquireValueType(type, TypeKind::Struct);
    }

    // PropertyBag 값의 배치 struct다(리플렉션 B9n — 그래프 1단계와 같다: 조회 몫 1 + 서술 수,
    // 생성 스레드면 없을 때 등록).
    Result<TypeLease> AcquirePropertyBagLayout(Span<const PropertyBagPropertyDesc> descs,
                                               PropertyBagError* reason) noexcept override {
        if (auto spent = Charge(1 + static_cast<uint64>(descs.Size())); !spent) {
            return Result<TypeLease>::Failure(spent.Error());
        }

        return transaction_.Registry().Types().PropertyBags().Acquire(descs, reason);
    }

    Result<void> CollectInstancedStruct(TypeId stored, TypeLease type) noexcept override {
        if (auto spent = Charge(sizeof(StoredInstancedStruct)); !spent) {
            return spent;
        }

        StoredInstancedStruct record;
        record.stored = stored;
        record.type = Move(type);
        if (!records_.instanced.TryPushBack(Move(record))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    Result<TypeLease> TakeInstancedStruct(TypeId stored) noexcept override {
        if (instanced_ >= records_.instanced.Size() ||
            !(records_.instanced[instanced_].stored == stored)) {
            return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<TypeLease>::Success(Move(records_.instanced[instanced_++].type));
    }

    Result<DecodedReference>
    ReadReference(ArchiveReader& reader,
                  const ReferenceExpectation& expectation) noexcept override {
        return ReadAny(reader, expectation, false);
    }

    Result<DecodedReference>
    ReadWeakReference(ArchiveReader& reader,
                      const ReferenceExpectation& expectation) noexcept override {
        return ReadAny(reader, expectation, true);
    }

    // 1단계는 Name 표시 문자열을 기록하고 intern 몫을 청구한다(그래프 1단계와 같다).
    Result<void> CollectName(StringView text) noexcept override {
        uint64 work = 0;
        if (!TryAdd(uint64{text.ByteCount()}, NameInternWork, work)) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        if (auto spent = Charge(work); !spent) {
            return spent;
        }

        StoredName stored;
        stored.text = text;
        if (!records_.names.TryPushBack(stored)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    Result<Name> TakeName(StringView text) noexcept override {
        if (name_ >= records_.names.Size() || !(records_.names[name_].text == text)) {
            return Result<Name>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<Name>::Success(records_.names[name_++].token);
    }

    // 1단계 Spend는 2단계 몫까지 두 배를 청구한다(건너뛰는 값은 한 배). 2단계는 청구하지 않는다.
    Result<void> Spend(uint64 work) noexcept override {
        if (!validate_) {
            return Result<void>::Success();
        }

        if (Skipping()) {
            return Charge(work);
        }

        uint64 doubled = 0;
        if (!TryMultiply(work, uint64{2}, doubled)) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        return Charge(doubled);
    }

    Result<void> ReserveApply(uint64 work) noexcept override {
        return validate_ && !Skipping() ? Charge(work) : Result<void>::Success();
    }

    Allocator& Scratch() noexcept override {
        return validate_ ? static_cast<Allocator&>(scratch_) : allocator_;
    }

    Allocator& ObservationScratch() noexcept override {
        return validate_ ? static_cast<Allocator&>(observation_) : allocator_;
    }

    // 2단계 전에 기록한 Name을 대상 Registry pool에 intern한다(None은 기본 Name).
    Result<void> InternNames() noexcept {
        NamePool* pool = transaction_.Registry().Names();
        for (StoredName& stored : records_.names) {
            if (IsNoneNameText(stored.text)) {
                stored.token = Name{};
                continue;
            }

            if (pool == nullptr) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            auto token = pool->TryIntern(stored.text);
            if (!token) {
                return Result<void>::Failure(token.Error());
            }

            stored.token = token.Value();
        }

        return Result<void>::Success();
    }

protected:
    // 1단계는 부분 Record reader로, 2단계는 보관한 FieldView payload로 연다.
    Result<ArchiveReader> OpenTopLevelValue(const FieldView& field) noexcept override {
        if (!validate_) {
            return ArchiveReader::Create(field.payload, Unlimited());
        }

        if (!record_) {
            return Result<ArchiveReader>::Failure(ErrorCode::InvalidArgument);
        }

        return record_->OpenValue(field);
    }

private:
    // 참조 하나를 읽는다. 1단계: 0은 null, 건너뛰는 값은 읽기만, 그 밖은 콜백으로 풀고 대상 형식을
    // 확인해 기록한다. 2단계: 같은 순서의 기록 handle이다(wire가 다르면 계약 위반).
    Result<DecodedReference> ReadAny(ArchiveReader& reader, const ReferenceExpectation& expectation,
                                     bool weak) noexcept {
        auto local = reader.ReadU32();
        if (!local) {
            return Result<DecodedReference>::Failure(local.Error());
        }

        DecodedReference decoded;
        decoded.isNull = local.Value() == 0;
        if (decoded.isNull) {
            return Result<DecodedReference>::Success(decoded);
        }

        if (!validate_) {
            if (reference_ >= records_.references.Size() ||
                records_.references[reference_].wire != local.Value() ||
                records_.references[reference_].weak != weak) {
                return Result<DecodedReference>::Failure(ErrorCode::InvalidArgument);
            }

            decoded.handle = records_.references[reference_++].handle;
            decoded.isNull = decoded.handle == ObjectHandle{};
            return Result<DecodedReference>::Success(decoded);
        }

        // 건너뛰는 값은 적용하지 않으므로 풀지 않는다(콜백의 진단이 두 번 나지 않게).
        if (Skipping()) {
            return Result<DecodedReference>::Success(decoded);
        }

        if (auto spent = Charge(1); !spent) {
            return Result<DecodedReference>::Failure(spent.Error());
        }

        auto resolved = references_.resolve(local.Value(), weak, references_.user);
        if (!resolved) {
            return Result<DecodedReference>::Failure(resolved.Error());
        }

        ResolvedReference kept;
        kept.wire = local.Value();
        kept.weak = weak;
        if (!(resolved.Value() == ObjectHandle{})) {
            auto checked = CheckTarget(resolved.Value(), expectation, weak);
            if (!checked) {
                return Result<DecodedReference>::Failure(checked.Error());
            }

            kept.handle = checked.Value();
        }

        if (!records_.references.TryPushBack(kept)) {
            return Result<DecodedReference>::Failure(ErrorCode::OutOfMemory);
        }

        decoded.handle = kept.handle;
        decoded.isNull = kept.handle == ObjectHandle{};
        return Result<DecodedReference>::Success(decoded);
    }

    // 참조 대상을 staged 참조 쓰기의 대상 규칙(생존 또는 이 트랜잭션의 공개 전 객체)으로 열고 기대
    // 형식(그래프와 같은 native 상속·schema 참조 계약)을 확인한다. 다른 Registry의 handle은 weak도
    // WrongContext다(그래프 import와 같다 — 죽음으로 보지 않는다). 죽은 weak 대상은 null이다.
    Result<ObjectHandle> CheckTarget(ObjectHandle target, const ReferenceExpectation& expectation,
                                     bool weak) noexcept {
        if (!transaction_.Registry().OwnsHandle(target)) {
            return Result<ObjectHandle>::Failure(ErrorCode::WrongContext);
        }

        auto actual = transaction_.AcquireType(target);
        if (!actual) {
            if (weak && actual.Error() == ErrorCode::StaleHandle) {
                return Result<ObjectHandle>::Success(ObjectHandle{});
            }

            return Result<ObjectHandle>::Failure(actual.Error());
        }

        if (expectation.staticNative && !actual.Value().IsNativeA(expectation.staticNative)) {
            return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
        }

        if (expectation.schemaType != Guid{}) {
            auto expected = transaction_.Registry().AcquireReferenceTargetType(
                transaction_.Access(), expectation.schemaType);
            if (!expected) {
                return Result<ObjectHandle>::Failure(expected.Error());
            }

            if (!actual.Value().SatisfiesReference(expected.Value())) {
                return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
            }
        }

        return Result<ObjectHandle>::Success(target);
    }

    ArchiveLimits Unlimited() const noexcept {
        ArchiveLimits limits;
        limits.maxTotalBytes = budget_.limits.maxBytes;
        limits.maxValueBytes = budget_.limits.maxValueBytes;
        limits.maxOperations = NumericLimits<uint64>::Max();
        limits.maxWork = NumericLimits<uint64>::Max();
        return limits;
    }

    Result<void> Charge(uint64 work) noexcept {
        auto spent = budget_.Spend(work);
        if (spent) {
            charged_ += work;
        }

        return spent;
    }

    // 1단계는 연 Record의 필드 수를 누계에 더한다.
    Result<RecordScope> Push(Result<RecordReader> opened) noexcept {
        if (!opened) {
            return Result<RecordScope>::Failure(opened.Error());
        }

        if (validate_) {
            if (auto counted = budget_.AddFields(opened.Value().FieldCount()); !counted) {
                return Result<RecordScope>::Failure(counted.Error());
            }
        }

        return PushRecord(Move(opened.Value()));
    }

    Allocator& allocator_;
    ConstructionContext& transaction_;
    Budget& budget_;
    const PartialRecordReferences& references_;
    PartialRecords& records_;
    const RecordReader* record_;
    bool validate_;
    BudgetAllocator scratch_;
    BudgetAllocator observation_;
    uint64 charged_ = 0;
    usize migration_ = 0;
    usize name_ = 0;
    usize class_ = 0;
    usize instanced_ = 0;
    usize reference_ = 0;
    // 건너뛰는 값의 struct 마이그레이션 결과다(2단계 기록이 아니다).
    Array<StoredStructMigration> skippedMigrations_;
};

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
    Array<StoredField> fields(allocator);
    {
        PartialDecodeContext validate(allocator, transaction, budget.Value(), options, references,
                                      records, schema.id, &reader.Value(), true);
        if (auto validated = ValidatePartialFields(lease.Value(), reader.Value(), budget.Value(),
                                                   validate, fields);
            !validated) {
            return validated;
        }
    }

    // 2단계: staged 쓰기. 실패(할당 등)는 트랜잭션을 그 오류로 고정한다(대상이 일부 바뀌었을 수
    // 있다).
    PartialDecodeContext apply(allocator, transaction, budget.Value(), options, references, records,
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
