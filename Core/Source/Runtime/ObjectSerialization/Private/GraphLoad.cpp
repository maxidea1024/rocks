#include "GraphInternal.h"
#include <Core/Algorithms.h>

// 그래프 복원 1단계(검증)다(Docs/Design/ObjectFoundations.ko.md 5.4절 — ObjectGraphStage::
// Validate의 본문 ValidateGraph): envelope 뒤 노드 출처·노드 정체성(GraphIdentity.cpp)·Record·값을
// 검증하고(참조 값의 범위와 외부 참조의 쓰임 집계 포함) 참조 token의 형식을 검사하며
// (GraphReferences.cpp) 2단계 몫의 작업량을 미리 청구한다. ObjectRegistry에 닿지 않는다.
namespace rocks {
namespace {

using namespace graph_detail;

// 1단계(검증) 문맥이다. 값 reader는 그래프 공유 예산으로 열고, 강한 참조 token을 범위 검사해
// 기록하며(외부 참조는 import마다 쓰임 — 출현 수·공통 플래그·Required — 도 모은다), 진단·수집을
// hook으로 보낸다. Spend는 2단계 몫까지 두 배, ReserveApply는 한 배를 청구한다(건너뛰는 값은
// 2단계가 읽지 않으므로 Spend는 한 배, ReserveApply는 청구하지 않는다). 관찰
// 할당(ObservationScratch)은 1단계에만 있는 일이라 Charge로 한 번만 청구한다.
class GraphValidateContext final : public FieldDecodeContext {
public:
    GraphValidateContext(Allocator& allocator, TypeRegistry& types, Budget& budget,
                         const ObjectGraphLoadOptions& options, usize objectCount,
                         Array<GraphExternalUse>& externalUses) noexcept
        : FieldDecodeContext(options.policy, options.hooks, ReferenceWire), allocator_(allocator),
          types_(types), budget_(budget), options_(options), objectCount_(objectCount),
          externalUses_(externalUses), scratch_(allocator, budget), observation_(allocator, *this),
          skippedMigrations_(allocator) {
    }

    // 관찰할 struct ID(정렬됨, 로드 동안 유효)를 정한다.
    void Observe(Span<const TypeId> sorted) noexcept {
        SetObservedStructs(sorted);
    }

    void BeginNode(LoadNode& node, const RecordReader* record, uint32 index) noexcept {
        node_ = &node;
        record_ = record;
        skippedMigrations_.Clear();
        SetObject(node.type, index);
    }

    // 필드 하나의 decode 전에 부른다. 그 필드가 참조를 기록하면 서로 다른 기대 형식마다 한 번만
    // 보관한다(필드의 기대 시작 위치를 기록해 [시작, 끝)에서 재사용한다).
    void BeginField() noexcept {
        charged_ = 0;
        expectationStart_ = node_ ? node_->expectations.Size() : 0;
    }

    uint64 Charged() const noexcept {
        return charged_;
    }

    Result<RecordScope> OpenRecord(const FieldView& field, TypeId expected, uint32 minVersion,
                                   uint32 maxVersion) noexcept override {
        if (field.wireType != static_cast<uint32>(WireType::Record)) {
            return Result<RecordScope>::Failure(ErrorCode::TypeMismatch);
        }

        const RecordReader* parent = CurrentRecord() ? CurrentRecord() : record_;
        if (!parent) {
            return Result<RecordScope>::Failure(ErrorCode::InvalidArgument);
        }

        // 최상위 struct는 2단계가 독립 reader로 다시 열며 payload 바이트를 청구하므로 그만큼 미리
        // 청구한다(1단계는 객체 Record가 이미 청구했다).
        if (!CurrentRecord()) {
            if (auto spent = Charge(field.payload.Size()); !spent) {
                return Result<RecordScope>::Failure(spent.Error());
            }
        }

        // 공유 예산으로 열고(header·색인만 청구 — 그 작업은 DecodeNode가 2단계 몫까지 청구한다)
        // 필드 수 한도는 남은 그래프 누계다.
        auto opened = parent->OpenRecordField(allocator_, field, expected, minVersion, maxVersion,
                                              budget_.RemainingFields());
        if (!opened) {
            return Result<RecordScope>::Failure(opened.Error());
        }

        if (auto counted = budget_.AddFields(opened.Value().FieldCount()); !counted) {
            return Result<RecordScope>::Failure(counted.Error());
        }

        return PushRecord(Move(opened.Value()));
    }

    // 필드 값 안의 Record 내용(Optional<값 struct>의 내부 — 리플렉션 B9e)이다. 맨 위(없으면 객체)
    // Record 입력 안의 범위를 같은 예산으로 연다(색인만 청구 — 내용 byte는 그 Record의 Open이 이미
    // 청구했다).
    Result<RecordScope> OpenRecordBytes(Span<const uint8> record, TypeId expected,
                                        uint32 minVersion, uint32 maxVersion) noexcept override {
        const RecordReader* parent = CurrentRecord() ? CurrentRecord() : record_;
        if (!parent) {
            return Result<RecordScope>::Failure(ErrorCode::InvalidArgument);
        }

        // 최상위 필드의 내용은 2단계가 단독 reader로 넘기고(내용 byte 청구) 단독 Record로 다시
        // 열므로(payload byte 청구) 그 두 배를 미리 청구한다(1단계는 객체 Record가 이미 청구했다 —
        // ReflectionExtensions.ko.md 1.2절 "뒤 단계 주의").
        if (!CurrentRecord()) {
            uint64 work = 0;
            if (!TryMultiply(uint64{record.Size()}, uint64{2}, work)) {
                return Result<RecordScope>::Failure(ErrorCode::CapacityExceeded);
            }

            if (auto spent = Charge(work); !spent) {
                return Result<RecordScope>::Failure(spent.Error());
            }
        }

        auto opened = parent->OpenNestedRecord(allocator_, record, expected, minVersion, maxVersion,
                                               budget_.RemainingFields());
        if (!opened) {
            return Result<RecordScope>::Failure(opened.Error());
        }

        if (auto counted = budget_.AddFields(opened.Value().FieldCount()); !counted) {
            return Result<RecordScope>::Failure(counted.Error());
        }

        return PushRecord(Move(opened.Value()));
    }

    Result<RecordScope> OpenMigratedRecord(Span<const uint8> record, TypeId expected,
                                           uint32 version) noexcept override {
        // 콜백 결과는 신뢰하지 않는다. 정확히 현재 버전의 envelope와 모든 TLV를 다시 검사한다.
        auto opened = RecordReader::Open(allocator_, record, expected, version, version,
                                         budget_.Record(), budget_.Shared());
        if (!opened) {
            return Result<RecordScope>::Failure(opened.Error());
        }

        if (auto counted = budget_.AddFields(opened.Value().FieldCount()); !counted) {
            return Result<RecordScope>::Failure(counted.Error());
        }

        return PushRecord(Move(opened.Value()));
    }

    Result<RecordListReader> OpenRecordList(const FieldView& field,
                                            TypeId itemSchema) noexcept override {
        if (field.wireType != static_cast<uint32>(WireType::RecordList)) {
            return Result<RecordListReader>::Failure(ErrorCode::TypeMismatch);
        }

        const RecordReader* parent = CurrentRecord() ? CurrentRecord() : record_;
        if (!parent) {
            return Result<RecordListReader>::Failure(ErrorCode::InvalidArgument);
        }

        // 최상위 목록은 2단계가 독립 reader로 다시 열며 항목 byte를 청구하므로 그만큼 미리
        // 청구한다(1단계는 객체 Record가 이미 청구했다). 항목은 색인 전용이다 — 그 작업은
        // DecodeNode의 reader 작업 Δ 2배가 덮는다.
        if (!CurrentRecord()) {
            if (auto spent = Charge(field.payload.Size()); !spent) {
                return Result<RecordListReader>::Failure(spent.Error());
            }
        }

        // 항목 수 한도는 남은 원소 누계로도 건다 — 색인을 할당하기 전에 AddElements와 같은
        // CapacityExceeded가 나게(2단계는 1단계가 판정했으므로 MaxArrayElements 그대로다).
        RecordListLimits limits = ArrayLoadLimits(budget_.limits);
        const uint32 remaining = budget_.RemainingElements();
        limits.maxItems = remaining < limits.maxItems ? remaining : limits.maxItems;
        return RecordListReader::OpenField(*parent, field, itemSchema, 1,
                                           NumericLimits<uint32>::Max(), limits);
    }

    Result<RecordScope> OpenListItem(RecordListReader& list, usize index) noexcept override {
        // 필드 수 한도는 남은 그래프 누계다(큰 항목이 누계 검사 전에 색인을 할당하지 않게).
        auto opened = list.OpenItem(index, budget_.RemainingFields());
        if (!opened) {
            return Result<RecordScope>::Failure(opened.Error());
        }

        if (auto counted = budget_.AddFields(opened.Value().FieldCount()); !counted) {
            return Result<RecordScope>::Failure(counted.Error());
        }

        return PushRecord(Move(opened.Value()));
    }

    Result<Span<const uint8>> MigrateStruct(TypeId type, uint32 fromVersion, uint32 toVersion,
                                            Span<const uint8> record) noexcept override {
        const FieldCodecFrame* frame = Current();
        if (!node_ || !frame || frame->structure.IsEmpty()) {
            return Result<Span<const uint8>>::Failure(ErrorCode::InvalidArgument);
        }

        // 원본 byte를 먼저 청구한다(소진된 예산으로 콜백을 실행하지 않는다 — 객체 경로와 같다).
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
        // 로드 옵션 override를 먼저 묻고(Unsupported면 다음), 타입이 등록한 마이그레이션을 쓴다.
        Result<Array<uint8>> migrated = Result<Array<uint8>>::Failure(ErrorCode::Unsupported);
        if (options_.migrateStruct) {
            migrated = options_.migrateStruct(allocator_, type, fromVersion, toVersion, record,
                                              options_.migrationUser);
        }

        if (!migrated && migrated.Error() == ErrorCode::Unsupported && own) {
            return own(allocator_, type, fromVersion, toVersion, record);
        }

        return migrated;
    }

    Result<Span<const uint8>> KeepMigratedField(TypeId type, uint32 fromVersion,
                                                Array<uint8>&& content) noexcept override {
        const usize bytes = content.Size();
        if (bytes > budget_.limits.maxBytes ||
            bytes > budget_.limits.maxMigrationBytes - budget_.migrationBytes) {
            return Result<Span<const uint8>>::Failure(ErrorCode::CapacityExceeded);
        }

        // 결과 byte를 이 문맥의 청구로 센다(reader 작업 Δ 청구와 이중이 되지 않게).
        if (auto spent = Charge(bytes); !spent) {
            return Result<Span<const uint8>>::Failure(spent.Error());
        }

        // 건너뛰는 값(skippedFlags)의 결과는 2단계가 소비하지 않으므로 노드 기록이 아니라 이 노드
        // 동안만 사는 보관에 둔다(검증 decode가 그 view를 읽는다).
        Array<StoredStructMigration>& kept =
            Skipping() ? skippedMigrations_ : node_->structMigrations;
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
        return budget_.AddFields(count);
    }

    // ClassRef 값의 클래스 판정이다(리플렉션 B9d2). 1단계는 TypeRegistry만 조회한다(잠금으로 보호 —
    // ObjectRegistry에 닿지 않는다). 조회 몫은 codec이 Spend했다.
    Result<TypeLease> AcquireClassReference(TypeId type, TypeId base) noexcept override {
        return detail::CheckClassReferenceLease(types_.Acquire(type), base, nullptr);
    }

    Result<void> AddElements(usize count) noexcept override {
        return budget_.AddElements(count);
    }

    // InstancedStruct 값의 담긴 struct다(리플렉션 B9j). 1단계는 TypeRegistry만 조회한다(잠금으로
    // 보호 — ObjectRegistry에 닿지 않는다). 조회 몫 1을 청구한다(2단계는 조회하지 않으므로 한 번).
    Result<TypeLease> AcquireInstancedStructType(TypeId type) noexcept override {
        if (auto spent = Charge(1); !spent) {
            return Result<TypeLease>::Failure(spent.Error());
        }

        return types_.AcquireValueType(type, TypeKind::Struct);
    }

    // PropertyBag 값의 배치 struct다(리플렉션 B9n). TypeRegistry 배치 표가 생성 스레드면 없을 때
    // 등록하고, 밖이면 등록된 배치만 연다(WrongThread — Docs/Design/ReflectionExtensions.ko.md
    // 28.3절 스레드). 조회 몫 1 + 서술 수를 청구한다(서술마다 검사·해시 — 2단계는 조회하지 않는다).
    Result<TypeLease> AcquirePropertyBagLayout(Span<const PropertyBagPropertyDesc> descs,
                                               PropertyBagError* reason) noexcept override {
        if (auto spent = Charge(1 + static_cast<uint64>(descs.Size())); !spent) {
            return Result<TypeLease>::Failure(spent.Error());
        }

        return types_.PropertyBags().Acquire(descs, reason);
    }

    // InstancedStruct 판정 하나를 노드의 기록에 더한다(리플렉션 B9j — 2단계가 같은 순서로 lease를
    // 값으로 옮긴다). 기록 메모리 몫(항목 byte)을 한 번 청구한다.
    Result<void> CollectInstancedStruct(TypeId stored, TypeLease type) noexcept override {
        if (!node_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto spent = Charge(sizeof(StoredInstancedStruct)); !spent) {
            return spent;
        }

        StoredInstancedStruct record;
        record.stored = stored;
        record.type = Move(type);
        if (!node_->instanced.TryPushBack(Move(record))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    Result<DecodedReference>
    ReadReference(ArchiveReader& reader,
                  const ReferenceExpectation& expectation) noexcept override {
        return ReadToken(reader, expectation, false);
    }

    // weak 참조는 노드 번호와 외부 참조 번호(GraphWeakExternalPolicy::Import — Docs/Design/
    // RocksStrata/17-StructuralChanges.ko.md 17.4절)를 받는다. 기대 형식은 강한 참조와 같이
    // token으로 기록해 모든 노드를 해석한 뒤 판정한다(weak token은 도달 검사가 따라가지 않는다).
    Result<DecodedReference>
    ReadWeakReference(ArchiveReader& reader,
                      const ReferenceExpectation& expectation) noexcept override {
        return ReadToken(reader, expectation, true);
    }

    // 참조 하나를 읽어 범위를 검사하고 non-null이면 token으로 기록한다.
    Result<DecodedReference>
    ReadToken(ArchiveReader& reader, const ReferenceExpectation& expectation, bool weak) noexcept {
        auto local = reader.ReadU32();
        if (!local) {
            return Result<DecodedReference>::Failure(local.Error());
        }

        // 외부 참조(ExternalReferenceBit | i)는 1 ≤ i ≤ externalCount, 노드 번호는 nodeCount
        // 이하다(그 밖 — 0x80000000 포함 — 은 파일 손상).
        const bool isExternal = (local.Value() & ExternalReferenceBit) != 0;
        const uint32 external = isExternal ? local.Value() & ~ExternalReferenceBit : 0;
        const bool inRange = isExternal ? external != 0 && external <= externalUses_.Size()
                                        : local.Value() <= objectCount_;
        if (!inRange) {
            return Result<DecodedReference>::Failure(ErrorCode::CorruptData);
        }

        DecodedReference decoded;
        decoded.isNull = local.Value() == 0;
        // 건너뛰는 값(skippedFlags)의 참조는 범위만 검사한다: 간선이 아니므로 token·기대 형식·외부
        // 참조 쓰임에 넣지 않는다(프리팹 11.3절 — 도달 검사·대상 형식 검사에 들지 않는다).
        if (decoded.isNull || Skipping()) {
            return Result<DecodedReference>::Success(decoded);
        }

        if (auto spent = Charge(1); !spent) {
            return Result<DecodedReference>::Failure(spent.Error());
        }

        // 기대 형식은 이 필드가 보관한 것([시작, 끝))에서 같은 값을 선형으로 찾아 재사용하고(비교
        // 수를 청구한다), 없으면 더한다. 한 필드 안 서로 다른 기대의 수는 스키마(참조 멤버 종류
        // 수)가 정하므로 배열 원소마다 불어나지 않는다.
        uint32 found = NoExpectation;
        for (usize index = expectationStart_; index < node_->expectations.Size(); ++index) {
            if (auto spent = Charge(1); !spent) {
                return Result<DecodedReference>::Failure(spent.Error());
            }

            if (node_->expectations[index].schemaType == expectation.schemaType &&
                node_->expectations[index].staticNative == expectation.staticNative) {
                found = static_cast<uint32>(index);
                break;
            }
        }

        if (found == NoExpectation) {
            if (!node_->expectations.TryPushBack(expectation)) {
                return Result<DecodedReference>::Failure(ErrorCode::OutOfMemory);
            }

            found = static_cast<uint32>(node_->expectations.Size() - 1);
        }

        ReferenceToken token;
        token.target = static_cast<uint32>(local.Value());
        token.expectation = found;
        token.weak = weak;
        token.requiredSingle =
            !weak && (EffectiveFlags() & static_cast<uint32>(FieldFlags::Required)) != 0 &&
            Current() != nullptr && Current()->field != nullptr &&
            Current()->field->value.kind == ValueKind::ObjectReference;
        if (!node_->tokens.TryPushBack(token)) {
            return Result<DecodedReference>::Failure(ErrorCode::OutOfMemory);
        }

        // 외부 참조의 쓰임은 저장의 GraphExternal과 같은 규칙으로 모은다(위치의 유효 플래그 —
        // 배열 원소는 배열 필드의 것).
        if (external != 0) {
            GraphExternalUse& use = externalUses_[external - 1];
            const uint32 flags = EffectiveFlags();
            ++use.occurrences;
            use.commonFlags &= flags;
            use.required = use.required || HasFlag(flags, FieldFlags::Required);
            use.weakOnly = use.weakOnly && weak;
        }

        return Result<DecodedReference>::Success(decoded);
    }

    // 검증한 Name 표시 문자열을 노드의 기록에 더하고 2a intern 몫(byte + NameInternWork)을 한 번
    // 청구한다(2단계는 intern하지 않으므로 Spend의 두 배가 아니다 — Charge로 세어 reader 작업 Δ
    // 청구와 겹치지 않는다).
    Result<void> CollectName(StringView text) noexcept override {
        if (!node_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        uint64 work = 0;
        if (!TryAdd(uint64{text.ByteCount()}, NameInternWork, work)) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        if (auto spent = Charge(work); !spent) {
            return spent;
        }

        StoredName stored;
        stored.text = text;
        if (!node_->names.TryPushBack(stored)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    // ClassRef 판정 하나를 노드의 기록에 더한다(리플렉션 B9d2 — 2단계가 같은 순서로 소비한다). 기록
    // 메모리 몫(항목 byte)을 한 번 청구한다(2단계는 조회하지 않으므로 Spend의 두 배가 아니다).
    Result<void> CollectClassReference(TypeId stored, bool nulled) noexcept override {
        if (!node_) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto spent = Charge(sizeof(StoredClassReference)); !spent) {
            return spent;
        }

        if (!node_->classes.TryPushBack(StoredClassReference{stored, nulled})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    Result<void> Spend(uint64 work) noexcept override {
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
        return Skipping() ? Result<void>::Success() : Charge(work);
    }

    Allocator& Scratch() noexcept override {
        return scratch_;
    }

    Allocator& ObservationScratch() noexcept override {
        return observation_;
    }

protected:
    Result<ArchiveReader> OpenTopLevelValue(const FieldView& field) noexcept override {
        if (!record_) {
            return Result<ArchiveReader>::Failure(ErrorCode::InvalidArgument);
        }

        return record_->OpenValue(field);
    }

private:
    static constexpr uint32 NoExpectation = NumericLimits<uint32>::Max();

    // 관찰 임시 값(관찰 struct 안 배열의 원소 버퍼 포함)의 할당기다. 단일 할당 한도 없이 바이트를
    // 이 문맥의 Charge로 청구한다 — 2단계는 관찰하지 않으므로 DecodeNode의 reader 작업 Δ 2배
    // 청구(charged_를 뺀 나머지)에 들어가지 않고 한 번만 센다.
    class ObservationAllocator final : public Allocator {
    public:
        ObservationAllocator(Allocator& allocator, GraphValidateContext& context) noexcept
            : allocator_(allocator), context_(context) {
        }

        Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
            if (auto charged = context_.Charge(bytes); !charged) {
                return Result<void*>::Failure(charged.Error());
            }

            return allocator_.Allocate(bytes, alignment, tag);
        }

        Result<void> Deallocate(void* value) noexcept override {
            return allocator_.Deallocate(value);
        }

        // 상위 allocator에 그대로 넘긴다(Allocator.h).
        void TrimMemory() noexcept override {
            allocator_.TrimMemory();
        }

        void MarkThreadIdle() noexcept override {
            allocator_.MarkThreadIdle();
        }

        void MarkThreadActive() noexcept override {
            allocator_.MarkThreadActive();
        }

    private:
        Allocator& allocator_;
        GraphValidateContext& context_;
    };

    Result<void> Charge(uint64 work) noexcept {
        auto spent = budget_.Spend(work);
        if (spent) {
            charged_ += work;
        }

        return spent;
    }

    Allocator& allocator_;
    TypeRegistry& types_;
    Budget& budget_;
    const ObjectGraphLoadOptions& options_;
    usize objectCount_;
    // 외부 참조 i의 쓰임이다(i − 1 위치, 크기 = externalCount).
    Array<GraphExternalUse>& externalUses_;
    BudgetAllocator scratch_;
    ObservationAllocator observation_;
    LoadNode* node_ = nullptr;
    const RecordReader* record_ = nullptr;
    uint64 charged_ = 0;
    usize expectationStart_ = 0;
    // 건너뛰는 값의 struct 마이그레이션 결과다(노드마다 비운다 — 2단계 기록이 아니다).
    Array<StoredStructMigration> skippedMigrations_;
};

Result<RecordReader> OpenRecord(Allocator& allocator, Span<const uint8> source, TypeId type,
                                uint32 version, Budget& budget) noexcept {
    // Record 트리는 그래프 공유 예산을 쓰므로 그 작업량이 그래프 누계에 바로 들어간다.
    auto record = RecordReader::Open(allocator, source, type, version, version, budget.Record(),
                                     budget.Shared());
    if (!record) {
        return record;
    }

    auto fields = budget.AddFields(record.Value().FieldCount());
    if (!fields) {
        return Result<RecordReader>::Failure(fields.Error());
    }

    return record;
}

// Record를 열고 버전을 판정하는 형이다. 선언 subobject 노드의 header 형이 표 형과 다르면 저장
// 형(recordLease)이고, 아니면 노드 형이다(Docs/Design/Prefab 16.40.5절).
TypeId RecordType(const LoadNode& node) noexcept {
    return node.recordLease.IsValid() ? node.recordLease.Schema().id : node.type;
}

const TypeLease& RecordLease(const LoadNode& node) noexcept {
    return node.recordLease.IsValid() ? node.recordLease : node.lease;
}

// 노드의 저장 Record를 연다(Record 버전이 저장 당시 스키마 버전이다 — graph v2 envelope는 버전을
// 따로 쓰지 않는다). Record의 schema가 RecordType과 다르면 CorruptData다(파일 손상 —
// Docs/Design/ObjectFoundations.ko.md 5.1절. Record 계층은 TypeMismatch로 알린다). 버전은
// node.version에 둔다.
Result<RecordReader> OpenStoredRecord(Allocator& allocator, LoadNode& node,
                                      Budget& budget) noexcept {
    auto record =
        RecordReader::Open(allocator, node.source, RecordType(node), 1,
                           NumericLimits<uint32>::Max(), budget.Record(), budget.Shared());
    if (!record) {
        return Result<RecordReader>::Failure(
            record.Error() == ErrorCode::TypeMismatch ? ErrorCode::CorruptData : record.Error());
    }

    auto fields = budget.AddFields(record.Value().FieldCount());
    if (!fields) {
        return Result<RecordReader>::Failure(fields.Error());
    }

    node.version = record.Value().SchemaVersion();
    return record;
}

Result<RecordReader> CurrentRecord(Allocator& allocator, LoadNode& node, Budget& budget,
                                   const ObjectGraphLoadOptions& options,
                                   GraphValidateContext& context) noexcept {
    auto record = OpenStoredRecord(allocator, node, budget);
    if (!record) {
        return record;
    }

    const uint32 target = RecordLease(node).Schema().version;
    if (node.version == target) {
        return record;
    }

    // 저장 버전이 더 높으면 migrate를 부르지 않는다(AS 5.3 타입 데이터 축 — 높으면 읽기 전용 열기).
    if (node.version > target) {
        if (options.policy.newerVersion != NewerVersionPolicy::LoadNewerSkippingUnknown) {
            return Result<RecordReader>::Failure(ErrorCode::Unsupported);
        }

        if (auto reported = context.Report(FieldDiagnosticKind::NewerVersion, node.version);
            !reported) {
            return Result<RecordReader>::Failure(reported.Error());
        }

        return record;
    }

    // 로드 옵션 override를 먼저 묻고 Unsupported거나 없으면 타입이 등록한 마이그레이션을 쓴다
    // (Docs/Design/Prefab/27-Pf7g0ClassMigrate.ko.md G5 — struct의 migrateStruct와 같은 순서).
    const RecordMigration own = RecordLease(node).Ops().migrate;
    if (options.migrate == nullptr && own == nullptr) {
        return Result<RecordReader>::Failure(ErrorCode::Unsupported);
    }

    auto spent = budget.Spend(node.source.Size());
    if (!spent) {
        return Result<RecordReader>::Failure(spent.Error());
    }

    Result<Array<uint8>> migrated = Result<Array<uint8>>::Failure(ErrorCode::Unsupported);
    if (options.migrate) {
        migrated = options.migrate(allocator, RecordType(node), node.version, target, node.source,
                                   options.migrationUser);
    }

    if (!migrated && migrated.Error() == ErrorCode::Unsupported && own) {
        migrated = own(allocator, RecordType(node), node.version, target, node.source);
    }

    if (!migrated) {
        return Result<RecordReader>::Failure(migrated.Error());
    }

    if (migrated.Value().Size() > budget.limits.maxBytes ||
        migrated.Value().Size() > budget.limits.maxMigrationBytes - budget.migrationBytes) {
        return Result<RecordReader>::Failure(ErrorCode::CapacityExceeded);
    }

    spent = budget.Spend(migrated.Value().Size());
    if (!spent) {
        return Result<RecordReader>::Failure(spent.Error());
    }

    budget.migrationBytes += migrated.Value().Size();
    node.migrated = Move(migrated.Value());
    // 콜백 결과는 trusted schema 값으로 간주하지 않는다. 새 envelope와 모든 TLV를 다시 검사한다.
    return OpenRecord(allocator, node.migrated.View(), RecordType(node), target, budget);
}

// BindStoredSubobjectType의 결과다.
enum class StoredSubobjectType : uint8 {
    // 저장 형이 표 형과 같다(또는 객체 노드·header를 읽지 못함 — OpenStoredRecord가 알린다).
    Same,
    // 저장 형 lease를 recordLease에 두었다(Record를 그 형으로 열고 필드를 ID로 표 형에 읽는다).
    Changed,
    // 저장 형이 미등록이고 모르는 노드 타입 건너뛰기 로드다 — Record를 적용하지 않는다.
    Unregistered
};

// 선언 subobject 노드의 Record header 형(저장 형)이 표 형과 다르면 저장 형 lease를 recordLease에
// 둔다(Docs/Design/Prefab 16.40.5절 — 그 사이 소유 클래스의 SubobjectClass 교체가 바뀌었다).
// 저장 형이 소유 필드 선언 형의 파생인지는 보지 않는다(필드는 ID로 읽는다 — 개정 174). 저장 형이
// 미등록이면 NotFound(skipUnknownNodeTypes면 Unregistered), 클래스가 아니면 CorruptData다(객체
// Record header가 클래스 아닌 형을 담을 수 없다). header 자체의 손상은 여기서 거르지 않고
// OpenStoredRecord가 알린다. 객체 노드는 무동작이다(header 형이 노드 형과 같아야 한다).
Result<StoredSubobjectType>
BindStoredSubobjectType(TypeRegistry& types, LoadNode& node,
                        const ObjectGraphLoadOptions& options) noexcept {
    using Out = Result<StoredSubobjectType>;
    if (node.kind != NodeKindDeclaredSubobject) {
        return Out::Success(StoredSubobjectType::Same);
    }

    auto header = ReadRecordHeader(node.source);
    if (!header || header.Value().schema == node.type) {
        return Out::Success(StoredSubobjectType::Same);
    }

    auto stored = types.Acquire(header.Value().schema);
    if (!stored) {
        if (stored.Error() == ErrorCode::NotFound && options.skipUnknownNodeTypes) {
            node.storedType = header.Value().schema;
            node.version = header.Value().schemaVersion;
            return Out::Success(StoredSubobjectType::Unregistered);
        }

        return Out::Failure(stored.Error() == ErrorCode::TypeMismatch ? ErrorCode::CorruptData
                                                                      : stored.Error());
    }

    node.storedType = header.Value().schema;
    node.recordLease = Move(stored.Value());
    return Out::Success(StoredSubobjectType::Changed);
}

// 1단계: 선언 subobject 노드(graph 형식 3 — Docs/Design/Prefab 10.4절)의 타입·이름을 소유 노드
// 타입의 펼친 subobject 표에서 채운다. 소유 노드는 앞의 객체 노드여야 하고(아니면 CorruptData),
// 표에 SubobjectGuid가 없으면(클래스에서 사라졌다) InvalidArgument다
// (같은 (소유 노드, SubobjectGuid) 두 번은 형제 유일성이 CorruptData로 거부한다). 이름은 소유 필드
// 도구 이름이다(소유 노드의 lease가 Stage 수명 동안 그 byte를 붙잡는다). 객체 노드는 무동작이다.
Result<void> ResolveDeclaredSubobjectNode(Array<LoadNode>& nodes, usize index) noexcept {
    LoadNode& node = nodes[index];
    if (node.kind != NodeKindDeclaredSubobject) {
        return Result<void>::Success();
    }

    if (node.outer == 0 || node.outer > index || nodes[node.outer - 1].kind != NodeKindObject ||
        !nodes[node.outer - 1].lease.IsValid()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    // 같은 (소유 노드, SubobjectGuid)는 같은 (Outer, 이름)이라 DecodeNode의 형제 유일성 검사가
    // CorruptData로 거부한다.

    const TypeSchema& owner = nodes[node.outer - 1].lease.Schema();
    for (usize entry = 0; entry < owner.subobjects.Size(); ++entry) {
        if (owner.subobjects[entry].id != node.subobjectId) {
            continue;
        }

        node.type = owner.subobjects[entry].type;
        node.subobjectIndex = static_cast<uint32>(entry);
        const Span<const char> name = SubobjectObjectName(owner, node.subobjectId);
        node.name = StringView(name.Data(), name.Size());
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 1단계: 노드 하나를 검증하고 필드 색인·참조 token을 보관한다. 생성자를 실행하지 않는다. 노드 표의
// 정체성 규칙(CheckNewObjectIdentity·형제 유일성 — identity)은 Record보다 먼저 본다(5.4절 노드 검사
// 순서). Record에 없는 영속 필드는 오류가 아니며 생성자 값(기준)을 유지한다(누락 = 기준 —
// Docs/Design/ObjectFoundations.ko.md 4절). 파일에 있는 필드마다 검증 뒤 MarkPresent를 한 번
// 부른다(A5 override 집합 자리 — detail::DecodeRecordField). Required 진단은 여기서 하지
// 않는다(적용 뒤 CheckRequiredFields).
Result<void> DecodeNode(Allocator& allocator, TypeRegistry& types, LoadNode& node, uint32 index,
                        Budget& budget, const ObjectGraphLoadOptions& options,
                        GraphValidateContext& context, NodeIdentityCheck& identity) noexcept {
    auto type = types.Acquire(node.type);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    node.lease = Move(type.Value());
    // 타입 기반 생성 거부는 모든 노드를 만들기 전에 판정한다.
    if (HasFlag(node.lease.Schema().flags, TypeFlags::Abstract) ||
        node.lease.Ops().construct == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto layout = ValidateLayout(node.lease, budget);
    if (!layout) {
        return layout;
    }

    // 노드 표의 outer는 0(그래프 밖) 또는 자기보다 앞의 노드(1..자기 번호 − 1)다 — index는 0부터라
    // outer ≤ index다.
    if (node.outer > index) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    // 노드 표의 이름·정책·대표 자식·경로 규칙과 형제 유일성을 생성 전에 판정한다(Registry 정책
    // 사본 — 2a의 Create는 노드 표 때문에 실패하지 않는다).
    if (auto identified = identity.Check(node, budget); !identified) {
        return identified;
    }

    auto storedType = BindStoredSubobjectType(types, node, options);
    if (!storedType) {
        return Result<void>::Failure(storedType.Error());
    }

    context.BeginNode(node, nullptr, index);
    if (storedType.Value() == StoredSubobjectType::Unregistered) {
        // 저장 형 스키마가 없어 버전을 판정할 수 없다 — Record를 적용하지 않고 표 형의 subobject
        // 기본값으로 둔다(Docs/Design/Prefab 16.40.5절 개정 174).
        return context.Report(FieldDiagnosticKind::SubobjectRecordSkipped, 0, node.storedType);
    }

    if (storedType.Value() == StoredSubobjectType::Changed) {
        if (auto reported =
                context.Report(FieldDiagnosticKind::SubobjectTypeChanged, 0, node.storedType);
            !reported) {
            return reported;
        }
    }

    auto record = CurrentRecord(allocator, node, budget, options, context);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    // 이 함수가 끝나면(성공·실패) 지역 Record를 가리키지 않게 한다.
    struct RecordBinding {
        GraphValidateContext& context;
        LoadNode& node;
        uint32 index;

        ~RecordBinding() {
            context.BeginNode(node, nullptr, index);
        }
    } binding{context, node, index};
    context.BeginNode(node, &record.Value(), index);
    const auto& schema = node.lease.Schema();
    // 저장 불가 클래스(Transient·Deprecated — 상속 포함, 리플렉션 B9h2) 노드는 정상으로 읽고 진단을
    // 낸다(받을 hook이 없으면 하지 않는다).
    if (HasFlag(schema.flags, TypeFlags::Transient)) {
        if (auto reported = context.Report(FieldDiagnosticKind::TransientType, 0, schema.id);
            !reported) {
            return reported;
        }
    }

    if (HasFlag(schema.flags, TypeFlags::Deprecated)) {
        if (auto reported = context.Report(FieldDiagnosticKind::DeprecatedType, 0, schema.id);
            !reported) {
            return reported;
        }
    }

    // Record 필드 순회 몫이다(빠진 필드를 도는 일은 없다 — 누락 = 기준).
    auto spent = budget.Spend(record.Value().FieldCount());
    if (!spent) {
        return spent;
    }

    // 빠진 필드가 많은 파일이 큰 schema를 가리켜도, 모르는 필드가 많아도 필요 이상으로 선할당하지
    // 않는다.
    const usize stored = record.Value().FieldCount() < schema.fields.Size()
                             ? record.Value().FieldCount()
                             : schema.fields.Size();
    auto reserved = node.fields.TryReserve(stored);
    if (!reserved) {
        return reserved;
    }

    for (usize fieldIndex = 0; fieldIndex < record.Value().FieldCount(); ++fieldIndex) {
        spent = budget.Spend(1);
        if (!spent) {
            return spent;
        }

        auto field = record.Value().Next();
        if (!field) {
            return Result<void>::Failure(field.Error());
        }

        usize schemaIndex = schema.fields.Size();
        for (usize candidate = 0; candidate < schema.fields.Size(); ++candidate) {
            spent = budget.Spend(1);
            if (!spent) {
                return spent;
            }

            if (schema.fields[candidate].id == field.Value().id) {
                schemaIndex = candidate;
                break;
            }
        }

        if (schemaIndex == schema.fields.Size()) {
            // 에디터 데이터 없는 빌드에서 컴파일에서 빠진 EditorOnly 필드는 모르는 필드가 아니다:
            // 진단 없이 건너뛴다(모르는 필드 정책이 Reject여도 — Docs/Design/BuildTargets 3.4절
            // BS2c). 저장 형이 다르면 그 형에만 있던 EditorOnly 필드도 그렇다(Docs/Design/Prefab
            // 16.40.5절 개정 174).
            if (IsEditorOnlyFieldId(schema, field.Value().id) ||
                (node.recordLease.IsValid() &&
                 IsEditorOnlyFieldId(node.recordLease.Schema(), field.Value().id))) {
                continue;
            }

            if (auto skipped = detail::SkipUnknownField(context, field.Value().id); !skipped) {
                return skipped;
            }

            continue;
        }

        // 이벤트 필드는 바인딩 기록이다(Docs/Design/EventReflection.ko.md ED21). Transient 이벤트는
        // 쓰지 않으므로 레코드에 있으면 읽은 byte의 손상이다(건너뛰는 정책이면 저장한 뒤에 표시가
        // 바뀐 것으로 본다).
        const bool event = IsEventField(schema.fields[schemaIndex]);
        if (HasFlag(schema.fields[schemaIndex].flags, FieldFlags::Transient)) {
            if (event && context.Policy().transientField == TransientFieldPolicy::Reject) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (auto skipped = detail::SkipTransientField(context, field.Value().id); !skipped) {
                return skipped;
            }

            continue;
        }

        // 이 데이터에 없어야 하는 플래그(쿠킹 로드의 EditorOnly)의 필드와 포함 필터(includeFlags —
        // 리플렉션 B9h1) 밖의 필드가 있으면 거부한다(최상위 필드의 유효 플래그는 필드 플래그다 —
        // struct 안 멤버는 DecodeStructRecord가 본다).
        if (context.IsExcluded(schema.fields[schemaIndex].flags) ||
            (context.Policy().includeFlags != 0 &&
             (schema.fields[schemaIndex].flags & context.Policy().includeFlags) == 0)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        // 형이 바뀐 저장 필드는 정책대로 건너뛴다(2단계 적용 목록에 넣지 않는다 — 모르는 필드와
        // 같다). 이벤트 필드는 바인딩 기록이라 판정하지 않는다.
        if (!event) {
            auto retyped =
                detail::SkipRetypedField(context, schema.fields[schemaIndex], field.Value());
            if (!retyped) {
                return Result<void>::Failure(retyped.Error());
            }

            if (retyped.Value()) {
                continue;
            }
        }

        // 건너뛰는 필드(skippedFlags — 프리팹 11.3절)는 검증만 하고 2단계 적용 목록에 넣지 않는다
        // (기록·참조 token·수집도 남기지 않는다 — FieldSkipScope).
        const bool skipped = context.IsSkipped(schema.fields[schemaIndex].flags);
        if (event) {
            const RuntimeEventOps* events = node.lease.EventOps(schemaIndex);
            if (events == nullptr) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            FieldScope eventScope(context, schema.fields[schemaIndex], schema.id, nullptr,
                                  StructView{}, FieldCodecFrame::NoIndex, nullptr);
            FieldSkipScope eventSkip(context, skipped);
            context.BeginField();
            const uint64 eventBefore = budget.Used();
            if (auto checked = DecodeEventBindings(field.Value(), context, nullptr, 0, schema.id,
                                                   schemaIndex, events);
                !checked) {
                return checked;
            }

            if (skipped) {
                continue;
            }

            // 2단계가 같은 기록을 다시 읽으므로 1단계 작업량만큼 미리 청구한다(값 필드와 같다).
            const uint64 eventUsed = budget.Used() - eventBefore;
            spent = budget.Spend(eventUsed > context.Charged() ? eventUsed - context.Charged() : 0);
            if (!spent) {
                return spent;
            }

            StoredField kept;
            kept.schemaIndex = schemaIndex;
            kept.view = field.Value();
            kept.events = events;
            if (!node.fields.TryPushBack(kept)) {
                platform::Fatal("Object graph field index reservation failed");
            }

            continue;
        }

        auto accessor = FindOps(node.lease, field.Value().id, budget);
        if (!accessor) {
            return Result<void>::Failure(accessor.Error());
        }

        FieldScope scope(context, schema.fields[schemaIndex], schema.id,
                         node.lease.FieldEnum(schemaIndex), node.lease.FieldStruct(schemaIndex),
                         FieldCodecFrame::NoIndex, node.lease.FieldKeyEnum(schemaIndex));
        FieldSkipScope skip(context, skipped);
        context.BeginField();
        const uint64 before = budget.Used();
        // 해석과 present 판정(override 집합 자리 — 지금은 무동작)을 한 곳에서 한다.
        auto decoded = detail::DecodeRecordField(*accessor.Value(), nullptr, ObjectHandle{},
                                                 field.Value(), context);
        if (!decoded) {
            return decoded;
        }

        // 건너뛴 필드는 2단계가 다시 읽지 않으므로 2단계 몫을 청구하지 않는다.
        if (skipped) {
            continue;
        }

        // 2단계는 같은 reader 호출을 다시 실행하므로 1단계 reader 작업량만큼 미리 청구한다.
        const uint64 used = budget.Used() - before;
        spent = budget.Spend(used > context.Charged() ? used - context.Charged() : 0);
        if (!spent) {
            return spent;
        }

        StoredField kept;
        kept.schemaIndex = schemaIndex;
        kept.ops = accessor.Value();
        kept.view = field.Value();
        if (!node.fields.TryPushBack(kept)) {
            // 모르는 필드를 뺀 수만큼 예약했으므로 실패하지 않는다.
            platform::Fatal("Object graph field index reservation failed");
        }
    }

    return Result<void>::Success();
}

} // namespace

namespace graph_detail {

Result<void> CheckLoadOptions(const ObjectGraphLoadOptions& options) noexcept {
    // 건너뛰기는 진단을 받을 곳이 있어야 한다(진단 없이 버리지 않는다).
    if (options.skipUnknownNodeTypes && options.hooks == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 값을 바꾸거나 모르는 내용을 건너뛰는 정책은 진단을 받을 곳이 있어야 한다. 노드 수·외부 참조
    // 수 상한은 local ID·외부 번호가 외부 참조 비트와 겹치지 않게 2^31 − 1 이하다(저장과 같다).
    if ((!options.hooks &&
         (options.policy.undeclaredEnum == UndeclaredEnumPolicy::ReportAndDefault ||
          options.policy.newerVersion == NewerVersionPolicy::LoadNewerSkippingUnknown ||
          options.policy.retypedField == RetypedFieldPolicy::SkipAndReport ||
          options.policy.transientField == TransientFieldPolicy::SkipAndReport)) ||
        options.limits.maxObjects > MaxNodeCount ||
        options.limits.maxExternalReferences > MaxExternalCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 건너뛰기(skippedFlags)와 제외·포함 필터는 뜻이 달라 겹치지 않아야 한다(프리팹 11.3절).
    if (DecodeFlagsOverlap(options.policy)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<UniquePtr<StageData>> ValidateGraph(Allocator& allocator, TypeRegistry& types,
                                           const RegistryPolicy& policy,
                                           const ObjectGraphLoadOptions& options,
                                           const ObjectGraphInput& input) noexcept {
    using Output = Result<UniquePtr<StageData>>;
    if (auto checked = CheckLoadOptions(options); !checked) {
        return Output::Failure(checked.Error());
    }

    auto budget = Budget::Create(allocator, options.limits);
    if (!budget) {
        return Output::Failure(budget.Error());
    }

    auto envelope = ReadEnvelope(allocator, input.bytes, budget.Value());
    if (!envelope) {
        return Output::Failure(envelope.Error());
    }

    // 노드 출처: 그래프의 NodeTable과 호출자 노드 표 중 정확히 하나다. NodeTable이면 BaseOuter
    // 비트가 hasBase와 같아야 하고, 호출자 노드 표는 nodeCount개다. 외부 참조의 선언
    // 타입(importTypes)은 externalCount개다. 빈 TypeId는 타입 없는 import(죽은 weak 대상 —
    // GraphWeakExternalPolicy::Import)이고 강한 값이 쓰면 ValidateReferenceTypes가 거부한다.
    const uint32 flags = envelope.Value().flags;
    const bool nodeTable = (flags & NodeTableFlag) != 0;
    const usize count = envelope.Value().nodes.Size();
    const uint32 externalCount = envelope.Value().externalCount;
    // 기준 Outer 요약의 경로 길이도 Registry 규칙(4 KiB) 안이어야 한다(호출자가 준 값 — 넘으면 어떤
    // 기준 Outer와도 맞지 않는다).
    if ((nodeTable && input.nodes.Size() != 0) || (!nodeTable && input.nodes.Size() == 0) ||
        (nodeTable && ((flags & BaseOuterFlag) != 0) != input.hasBase) ||
        (!nodeTable && input.nodes.Size() != count) || input.importTypes.Size() != externalCount ||
        (input.hasBase && input.base.pathBytes > MaxObjectPathBytes) ||
        (options.skipNodes.Size() != 0 && options.skipNodes.Size() != count) ||
        (!input.baseNames.IsEmpty() && (!nodeTable || !input.hasBase))) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    // 선언 타입 표 검사 몫이다(빈 TypeId 판정은 ValidateReferenceTypes가 한다).
    if (auto spent = budget.Value().Spend(externalCount); !spent) {
        return Output::Failure(spent.Error());
    }

    if (!input.baseNames.IsEmpty()) {
        if (auto spent = budget.Value().Spend(count); !spent) {
            return Output::Failure(spent.Error());
        }

        usize renamed = 0;
        for (LoadNode& node : envelope.Value().nodes) {
            if (node.outer != 0) {
                continue;
            }

            if (renamed < input.baseNames.Size()) {
                node.name = input.baseNames[renamed];
            }

            ++renamed;
        }

        if (renamed != input.baseNames.Size()) {
            return Output::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!nodeTable) {
        // 호출자 노드 표를 노드에 옮긴다(이름은 호출자 byte를 빌린다). 타입 0은 NodeTable과 같이
        // 손상이다.
        if (auto spent = budget.Value().Spend(count); !spent) {
            return Output::Failure(spent.Error());
        }

        for (usize index = 0; index < count; ++index) {
            const GraphNodeDesc& desc = input.nodes[index];
            if (desc.type == TypeId{}) {
                return Output::Failure(ErrorCode::InvalidArgument);
            }

            LoadNode& node = envelope.Value().nodes[index];
            node.type = desc.type;
            node.outer = desc.outer;
            node.name = desc.name;
            // 타입과 이름은 ResolveDeclaredSubobjectNode가 소유 타입의 표에서 다시 정한다. 저장한
            // 타입은 Record 헤더에도 있고 둘이 달라서는 안 된다(보통 노드는 Record를 열 때 본다).
            if (desc.subobjectId != Guid{}) {
                auto header = ReadRecordHeader(node.source);
                if (header && header.Value().schema != desc.type) {
                    return Output::Failure(ErrorCode::CorruptData);
                }

                node.kind = NodeKindDeclaredSubobject;
                node.subobjectId = desc.subobjectId;
            }
        }
    }

    // 노드는 여기서 자리를 잡은 뒤 옮기지 않는다(FieldView가 node.migrated를 가리킨다).
    auto made = UniquePtr<StageData>::TryMake(allocator, allocator, Move(budget.Value()),
                                              Move(envelope.Value()));
    if (!made) {
        return Output::Failure(made.Error());
    }

    StageData& data = *made.Value();
    Array<LoadNode>& nodes = data.envelope.nodes;
    // 외부 참조 i의 쓰임(출현 0·공통 플래그 ~0·Required 아님에서 시작 — 노드 출처에서 청구했다).
    if (auto resized = data.externalUses.TryResize(externalCount); !resized) {
        return Output::Failure(resized.Error());
    }

    GraphValidateContext context(allocator, types, data.budget, options, nodes.Size(),
                                 data.externalUses);
    // 관찰할 struct ID를 정렬해 둔다(미등록 NotFound, 참조(강한·weak)나 Name을 담는 struct
    // InvalidArgument — 관찰 값은 1단계 임시 값인데 1단계는 참조 대상도 Name 토큰도 만들 수 없다).
    Array<TypeId> observed(allocator);
    if (options.hooks) {
        const Span<const TypeId> requested = options.hooks->ObservedStructs();
        auto reserved = observed.TryReserve(requested.Size());
        if (!reserved) {
            return Output::Failure(reserved.Error());
        }

        for (TypeId id : requested) {
            auto spent = data.budget.Spend(1);
            if (!spent) {
                return Output::Failure(spent.Error());
            }

            auto lease = types.AcquireValueType(id, TypeKind::Struct);
            if (!lease) {
                return Output::Failure(lease.Error());
            }

            // InstancedStruct를 담은 struct도 관찰하지 않는다(리플렉션 B9j — 1단계 임시 값에 담긴
            // 타입의 lease를 둘 곳이 없다).
            if (lease.Value().Struct().ContainsStrongReference() ||
                lease.Value().Struct().ContainsWeakReference() ||
                lease.Value().Struct().ContainsName() ||
                lease.Value().Struct().ContainsInstancedStruct()) {
                return Output::Failure(ErrorCode::InvalidArgument);
            }

            if (!observed.TryPushBack(id)) {
                platform::Fatal("Object graph observed struct reservation failed");
            }
        }

        uint64 sortWork = 0;
        if (!TryMultiply(uint64{observed.Size()}, uint64{64}, sortWork)) {
            return Output::Failure(ErrorCode::Overflow);
        }

        auto spent = data.budget.Spend(sortWork);
        if (!spent) {
            return Output::Failure(spent.Error());
        }

        algo::Sort(observed.View(), [](TypeId left, TypeId right) noexcept {
            return left.high != right.high ? left.high < right.high : left.low < right.low;
        });
        context.Observe(observed.View());
    }

    NodeIdentityCheck identity(allocator, policy, input.hasBase, input.base);
    if (auto reserved = identity.Reserve(nodes.Size()); !reserved) {
        return Output::Failure(reserved.Error());
    }

    usize references = 0;
    usize nameBytes = 0;
    usize declaredSubobjects = 0;
    Array<uint32> vanished(allocator);
    for (usize index = 0; index < nodes.Size(); ++index) {
        // 삭제 건너뛰기(skipNodes — Docs/Design/Prefab 13.5절 P4-D5): 표지 노드와 Outer가 삭제로
        // 건너뛴 노드인 노드. 진단은 내지 않는다(호출자가 고른 것이다). 선언 subobject 노드를 직접
        // 표지하면 InvalidArgument다(소유 객체가 늘 만든다 — 소유 노드를 표지한다).
        // 사라진 선언 subobject(skipMissingSubobjects)의 자손도 이 길로 건너뛴다.
        const auto remove = [&]() noexcept {
            nodes[index].skipped = true;
            nodes[index].removed = true;
            data.envelope.anyRemoved = true;
            identity.Skip(nodes[index]);
        };
        {
            const LoadNode& node = nodes[index];
            const bool marked = options.skipNodes.Size() != 0 && options.skipNodes[index] != 0;
            if (marked && node.kind == NodeKindDeclaredSubobject) {
                return Output::Failure(ErrorCode::InvalidArgument);
            }

            if (marked ||
                (node.outer != 0 && node.outer <= index && nodes[node.outer - 1].removed)) {
                remove();
                continue;
            }
        }

        // 건너뛰기(skipUnknownNodeTypes — LevelPackage 2.5절 LP9): Outer가 건너뛴 노드인 노드,
        // 타입이 미등록인 객체 노드. outer 범위 손상은 건너뛰지 않고 아래 검사가 거부한다.
        if (options.skipUnknownNodeTypes) {
            LoadNode& node = nodes[index];
            int64 reason = 0;
            if (node.outer != 0 && node.outer <= index && nodes[node.outer - 1].skipped) {
                reason = UnknownNodeSkippedOuter;
            } else if (node.kind == NodeKindObject && node.type != TypeId{}) {
                auto probe = types.Acquire(node.type);
                if (!probe && probe.Error() == ErrorCode::NotFound) {
                    reason = UnknownNodeSkippedType;
                }
            }

            if (reason != 0) {
                if (index == 0) {
                    return Output::Failure(ErrorCode::NotFound);
                }

                node.skipped = true;
                identity.Skip(node);
                FieldDiagnostic diagnostic;
                diagnostic.kind = FieldDiagnosticKind::UnknownNodeSkipped;
                diagnostic.objectType = reason == UnknownNodeSkippedType ? node.type : TypeId{};
                diagnostic.objectIndex = static_cast<uint32>(index);
                diagnostic.value = reason;
                if (auto reported = options.hooks->Report(diagnostic); !reported) {
                    return Output::Failure(reported.Error());
                }

                continue;
            }
        }

        if (auto resolved = ResolveDeclaredSubobjectNode(nodes, index); !resolved) {
            // InvalidArgument는 표에 그 항목이 없을 때만 온다(손상은 CorruptData다).
            if (!options.skipMissingSubobjects || resolved.Error() != ErrorCode::InvalidArgument) {
                return Output::Failure(resolved.Error());
            }

            remove();
            nodes[index].vanished = true;
            if (auto noted = vanished.TryPushBack(static_cast<uint32>(index)); !noted) {
                return Output::Failure(noted.Error());
            }

            if (options.hooks != nullptr) {
                FieldDiagnostic diagnostic;
                diagnostic.kind = FieldDiagnosticKind::UnknownNodeSkipped;
                diagnostic.objectIndex = static_cast<uint32>(index);
                diagnostic.value = UnknownNodeSkippedSubobject;
                if (auto reported = options.hooks->Report(diagnostic); !reported) {
                    return Output::Failure(reported.Error());
                }
            }

            continue;
        }

        auto decoded = DecodeNode(allocator, types, nodes[index], static_cast<uint32>(index),
                                  data.budget, options, context, identity);
        if (!decoded) {
            return Output::Failure(decoded.Error());
        }

        references += nodes[index].tokens.Size();
        nameBytes += nodes[index].name.ByteCount();
        // 2a가 객체 노드마다 만드는 선언 subobject(그래프에 항목이 없는 새 subobject 포함)도 2단계
        // 생성 몫이다(노드마다 MaxClassSubobjects 이하).
        if (nodes[index].kind == NodeKindObject) {
            declaredSubobjects += nodes[index].lease.Schema().subobjects.Size();
        }
    }

    // 사라진 노드는 이름이 없어 형제 유일성 검사를 지나간다. 같은 (소유 노드, SubobjectGuid)가
    // 둘이면 클래스가 바뀐 것이 아니라 손상이다.
    if (vanished.Size() > 1) {
        if (auto spent = data.budget.Spend(uint64{vanished.Size()} * 64); !spent) {
            return Output::Failure(spent.Error());
        }

        algo::Sort(vanished.View(), [&nodes](uint32 left, uint32 right) noexcept {
            return nodes[left].outer != nodes[right].outer
                       ? nodes[left].outer < nodes[right].outer
                       : GuidLess(nodes[left].subobjectId, nodes[right].subobjectId);
        });
        for (usize index = 1; index < vanished.Size(); ++index) {
            const LoadNode& previous = nodes[vanished[index - 1]];
            const LoadNode& current = nodes[vanished[index]];
            if (previous.outer == current.outer && previous.subobjectId == current.subobjectId) {
                return Output::Failure(ErrorCode::CorruptData);
            }
        }
    }

    // Required 단일 참조의 대상이 건너뛴 노드면 그 노드도 건너뛰고, Outer를 따라 자손도
    // 건너뛴다(LP9 — 바뀌지 않을 때까지 노드 순서로 되풀이해 결정적이다. 훑는 일은 예산으로
    // 청구한다). 삭제로 건너뛴 노드(skipNodes)는 Required로 번지지 않는다(P4-D5 — 그 값은 null로
    // 남아 Required 검사가 RequiredMissing으로 진단한다).
    for (bool changed = options.skipUnknownNodeTypes; changed;) {
        changed = false;
        for (usize index = 0; index < nodes.Size(); ++index) {
            LoadNode& node = nodes[index];
            if (node.skipped) {
                continue;
            }

            if (auto spent = data.budget.Spend(uint64{node.tokens.Size()} + 1); !spent) {
                return Output::Failure(spent.Error());
            }

            int64 reason = 0;
            if (node.outer != 0 && nodes[node.outer - 1].skipped) {
                reason = UnknownNodeSkippedOuter;
            } else {
                for (const ReferenceToken& token : node.tokens) {
                    if (token.requiredSingle && ExternalIndexOf(token) == 0 &&
                        nodes[token.target - 1].skipped && !nodes[token.target - 1].removed) {
                        reason = UnknownNodeSkippedRequiredTarget;
                        break;
                    }
                }
            }

            if (reason == 0) {
                continue;
            }

            // 선언 subobject 노드는 소유 객체가 만들 때 함께 생기므로 그것만 뺄 수 없다 — Required
            // 대상 때문이면 소유 노드를 건너뛴다(그 노드는 다음 훑기에서 Outer 규칙으로 따라간다).
            usize victim = index;
            if (reason == UnknownNodeSkippedRequiredTarget &&
                node.kind == NodeKindDeclaredSubobject) {
                victim = node.outer - 1;
            }

            if (victim == 0) {
                return Output::Failure(ErrorCode::NotFound);
            }

            nodes[victim].skipped = true;
            changed = true;
            FieldDiagnostic diagnostic;
            diagnostic.kind = FieldDiagnosticKind::UnknownNodeSkipped;
            diagnostic.objectType = nodes[victim].type;
            diagnostic.objectIndex = static_cast<uint32>(victim);
            diagnostic.value = reason;
            if (auto reported = options.hooks->Report(diagnostic); !reported) {
                return Output::Failure(reported.Error());
            }
        }
    }

    if (auto typed = ValidateReferenceTypes(allocator, types, data, input.importTypes); !typed) {
        return Output::Failure(typed.Error());
    }

    // 2단계의 노드 생성(노드 수 + 이름 byte)·Commit·staged 간선 검증 몫과 2b의 imports 확인 몫
    // (import마다 타입 조회 + 기록한 쌍마다 판정)을 미리 청구한다(2단계는 예산으로 실패하지
    // 않는다).
    uint64 phaseTwo = 0;
    if (!TryAdd(static_cast<uint64>(nodes.Size()) + 1, static_cast<uint64>(references), phaseTwo) ||
        !TryAdd(phaseTwo, static_cast<uint64>(nameBytes), phaseTwo) ||
        !TryAdd(phaseTwo, static_cast<uint64>(externalCount), phaseTwo) ||
        !TryAdd(phaseTwo, static_cast<uint64>(data.importChecks.Size()), phaseTwo) ||
        !TryAdd(phaseTwo, static_cast<uint64>(declaredSubobjects), phaseTwo)) {
        return Output::Failure(ErrorCode::Overflow);
    }

    if (auto spent = data.budget.Spend(phaseTwo); !spent) {
        return Output::Failure(spent.Error());
    }

    return Output::Success(Move(made.Value()));
}

} // namespace graph_detail

} // namespace rocks
